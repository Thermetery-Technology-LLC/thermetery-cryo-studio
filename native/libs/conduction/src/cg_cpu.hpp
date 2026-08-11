// ============================================================================================
// cg_cpu.hpp — entry point for the deterministic threaded PCG over an assembled system.
// ============================================================================================
#pragma once

#include "assemble.hpp"
#include "cryo/conduction.hpp"

namespace cryo::conduction {

/// Solve the assembled SPD system A·x = b with deterministic Jacobi-PCG (D-N5). `threadCount`
/// steers the parallel-for width only; the result is byte-identical for any thread count.
/// Precondition: !A.earlyOut (the early-out solutions are returned by solveConduction directly).
ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  int threadCount);

/// Corruption tripwire (crash-20260810-063346): index of the first neighbor-table entry
/// outside [-1, n), or −1 when clean. Shared by the CPU loop (entry + 50-iteration cadence)
/// and the GPU upload path so a scribbled table becomes a clean solver error, never a wild
/// pointer chase on a worker thread or the device.
int64_t firstBadNeighborEntry(const int32_t* nbTable, int64_t n);

}  // namespace cryo::conduction
