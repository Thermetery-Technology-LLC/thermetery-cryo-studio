// ============================================================================================
// cg_cpu.hpp — entry point for the deterministic threaded PCG over an assembled system.
// ============================================================================================
#pragma once

#include <vector>

#include "assemble.hpp"
#include "cryo/conduction.hpp"

namespace cryo::conduction {

class ThreadPool;

/// Scratch storage retained by a CPU backend between solves. Every value used by a solve is
/// overwritten before it is read; retaining capacity does not retain a numerical warm start.
/// Equal-size solves reuse storage. A size change releases mismatched buffers before allocating
/// the new size, bounding retained capacity to the current solve instead of the largest past one.
/// A workspace, like its pool, must be used by only one solve at a time.
struct CpuWorkspace {
  std::vector<double> x, r, z, p, q;
};

/// Solve the assembled SPD system A·x = b with deterministic Jacobi-PCG (D-N5). `threadCount`
/// is embodied by the caller-owned pool; its width steers only the parallel-for distribution and
/// cannot change the result. Precondition: !A.earlyOut (the early-out solutions are returned by
/// the caller before entering PCG). The pool is single-dispatcher; callers must not invoke this
/// function concurrently with the same pool.
///
/// `monitor` (null or empty: no reports) receives, on the calling thread and never inside a
/// parallel pass, the iteration-0 report right after the initial residual is appended to
/// residualHistory, then one report per iteration right after that iteration's residual is
/// appended, each before the convergence test reads it (SolveIteration in conduction.hpp). A
/// SolveCancelled it throws propagates out of this function unchanged; the workspace stays fit
/// for a later solve, which rewrites every value before it reads it.
ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  ThreadPool& pool, const SolveMonitor* monitor = nullptr);
/// Reuse caller-owned vector capacity as well as the pool. The caller serializes access to both.
ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  ThreadPool& pool, CpuWorkspace& workspace,
                                  const SolveMonitor* monitor = nullptr);
/// Compatibility path for non-CPU backends that have already assembled a system and need the
/// deterministic CPU fallback.  The pool is intentionally ephemeral for this one-off path.
ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  int threadCount, const SolveMonitor* monitor = nullptr);

/// Corruption tripwire (crash-20260810-063346): index of the first neighbor-table entry
/// outside [-1, n), or −1 when clean. Shared by the CPU loop (entry + 50-iteration cadence)
/// and the GPU upload path so a scribbled table becomes a clean solver error, never a wild
/// pointer chase on a worker thread or the device.
int64_t firstBadNeighborEntry(const int32_t* nbTable, int64_t n);

}  // namespace cryo::conduction
