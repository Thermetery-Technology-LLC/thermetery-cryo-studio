// ============================================================================================
// cg_cpu.hpp — entry point for the deterministic threaded PCG over an assembled system.
// ============================================================================================
#pragma once

#include "assemble.hpp"
#include "cryo/conduction.hpp"

namespace cryo::conduction {

class ThreadPool;

/// Solve the assembled SPD system A·x = b with deterministic Jacobi-PCG (D-N5). `threadCount`
/// is embodied by the caller-owned pool; its width steers only the parallel-for distribution and
/// cannot change the result. Precondition: !A.earlyOut (the early-out solutions are returned by
/// the caller before entering PCG). The pool is single-dispatcher; callers must not invoke this
/// function concurrently with the same pool.
ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  ThreadPool& pool);
/// Compatibility path for non-CPU backends that have already assembled a system and need the
/// deterministic CPU fallback.  The pool is intentionally ephemeral for this one-off path.
ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  int threadCount);

}  // namespace cryo::conduction
