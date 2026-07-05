// ============================================================================================
// solve.cpp — solveConduction() top-level: assemble the system, then run the deterministic PCG
// (or return the assembly's early-out solution). Mirrors the structure of fdm.ts
// solveConduction: the front half is assembly (assemble.cpp), the back half is the PCG loop
// (cg_cpu.cpp), and the early-return singular/all-excluded paths short-circuit before the solve.
// ============================================================================================
#include "assemble.hpp"
#include "cg_cpu.hpp"
#include "cryo/conduction.hpp"

namespace cryo::conduction {

ConductionSolution solveConduction(const ConductionProblem& problem, int threadCount) {
  AssembledSystem A = assemble(problem);
  if (A.earlyOut) return A.solution;
  return solveAssembled(A, problem, threadCount);
}

}  // namespace cryo::conduction
