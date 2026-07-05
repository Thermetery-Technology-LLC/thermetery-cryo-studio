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

}  // namespace cryo::conduction
