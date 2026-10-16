// Fixed-work CPU scaling harness. Assembly and pool startup are outside measured intervals;
// each solve uses the compatibility overload's local workspace, matching the external audit.
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <exception>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "assemble.hpp"
#include "cg_cpu.hpp"
#include "cryo/conduction.hpp"
#include "thread_pool.hpp"

namespace {
using namespace cryo::conduction;
constexpr int64_t kMaxCells = 32000000;

bool positiveInteger(const char* text, int64_t maximum, int64_t& value) {
  const char* end = text + std::strlen(text);
  if (text == end || *text < '0' || *text > '9') return false;
  const auto parsed = std::from_chars(text, end, value);
  return parsed.ec == std::errc() && parsed.ptr == end && value > 0 && value <= maximum;
}

double processCpuSeconds() {
#ifdef _WIN32
  FILETIME created{}, exited{}, kernel{}, user{};
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
    throw std::runtime_error("GetProcessTimes failed");
  const auto ticks = [](FILETIME value) {
    return (static_cast<uint64_t>(value.dwHighDateTime) << 32) | value.dwLowDateTime;
  };
  return static_cast<double>(ticks(kernel) + ticks(user)) * 1e-7;
#else
  const std::clock_t ticks = std::clock();
  if (ticks == static_cast<std::clock_t>(-1)) throw std::runtime_error("std::clock failed");
  return static_cast<double>(ticks) / static_cast<double>(CLOCKS_PER_SEC);
#endif
}

uint64_t fieldHash(const std::vector<double>& field) {
  // Same word-at-a-time FNV-style diagnostic used by the external audit harness.
  uint64_t hash = 14695981039346656037ull;
  for (double value : field) {
    uint64_t bits = 0;
    static_assert(sizeof(bits) == sizeof(value));
    std::memcpy(&bits, &value, sizeof(bits));
    hash ^= bits;
    hash *= 1099511628211ull;
  }
  return hash;
}

int run(int argc, char** argv) {
  if (argc != 8) {
    std::fprintf(stderr, "Usage: cpu_scaling_bench scalar|perface THREADS NX NY NZ ITERATIONS REPEATS\n"
                         "Bounds: threads 1..256, cells <=32000000, iterations 1..1000000, "
                         "repeats 1..1000; all integers positive.\n");
    return 2;
  }
  const std::string_view mode{argv[1]};
  int64_t threads = 0, nx = 0, ny = 0, nz = 0, iterations = 0, repeats = 0;
  if ((mode != "scalar" && mode != "perface") ||
      !positiveInteger(argv[2], 256, threads) || !positiveInteger(argv[3], kMaxCells, nx) ||
      !positiveInteger(argv[4], kMaxCells, ny) || !positiveInteger(argv[5], kMaxCells, nz) ||
      !positiveInteger(argv[6], 1000000, iterations) || !positiveInteger(argv[7], 1000, repeats)) {
    std::fprintf(stderr, "Invalid mode or positive integer argument; run without arguments for bounds.\n");
    return 2;
  }
  int64_t cells = 1;
  for (const int64_t dimension : {nx, ny, nz}) {
    if (cells > kMaxCells / dimension) {
      std::fprintf(stderr, "Grid exceeds the 32000000-cell limit.\n");
      return 2;
    }
    cells *= dimension;
  }

  ConductionProblem problem;
  problem.nx = nx; problem.ny = ny; problem.nz = nz;
  problem.dx = 1e-3; problem.k = 390.0;
  problem.solid = freezeMask(std::vector<uint8_t>(static_cast<std::size_t>(cells), 1));
  const double power = 200.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j)
    for (int64_t i = 0; i < nx; ++i) {
      problem.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      problem.neumann.push_back({i + nx * j, power});
    }
  if (mode == "perface") {
    std::vector<double> conductivity(static_cast<std::size_t>(cells), problem.k);
    for (int64_t i = 0; i < cells / 2; ++i) conductivity[static_cast<std::size_t>(i)] = 130.0;
    problem.cellK = freezeField(std::move(conductivity));
  }
  problem.tolerance = 0.0;
  problem.maxIterations = iterations;
  const AssembledSystem assembled = assemble(problem);
  if (assembled.earlyOut) throw std::runtime_error("fixture assembly returned an early-out result");
  ThreadPool pool(static_cast<int>(threads));
  auto warm = problem;
  warm.maxIterations = 2;
  (void)solveAssembled(assembled, warm, pool);

  std::puts("mode,threads,cells,rep,wall_seconds,cpu_seconds,iterations,residual,T_hash,ok");
  for (int64_t repeat = 0; repeat < repeats; ++repeat) {
    const double cpuStart = processCpuSeconds();
    const auto start = std::chrono::steady_clock::now();
    const ConductionSolution solution = solveAssembled(assembled, problem, pool);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const double cpu = processCpuSeconds() - cpuStart;
    const bool expectedLimit = solution.error.rfind("CG did not converge in ", 0) == 0;
    if (solution.iterations != iterations || !std::isfinite(solution.residual) ||
        (!solution.ok && !expectedLimit)) {
      std::fprintf(stderr, "Unexpected fixed-work exit: %s\n", solution.error.c_str());
      return 1;
    }
    // tolerance=0 normally returns ok=0 at the iteration limit; that is expected fixed work.
    std::printf("%s,%lld,%lld,%lld,%.9f,%.6f,%lld,%.17g,%llu,%d\n", argv[1],
                static_cast<long long>(threads), static_cast<long long>(cells),
                static_cast<long long>(repeat), wall, cpu, static_cast<long long>(solution.iterations),
                solution.residual, static_cast<unsigned long long>(fieldHash(solution.T)),
                solution.ok ? 1 : 0);
    std::fflush(stdout);
  }
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    return run(argc, argv);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "cpu_scaling_bench: %s\n", error.what());
    return 1;
  }
}
