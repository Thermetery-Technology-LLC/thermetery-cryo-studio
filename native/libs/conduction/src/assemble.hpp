// ============================================================================================
// assemble.hpp — the assembled linear system produced from a ConductionProblem, plus the
// active-cell mapping needed to scatter the solution back onto the full grid.
//
// Assembly is a verbatim-semantics port of the fdm.ts front half of solveConduction:
// per-cell Robin accumulation, connected-component exclusion, active renumbering, the neighbor
// table (6 per cell, −1 sentinel, fixed −x/+x/−y/+y/−z/+z order matching CG_KERNELS.md
// binding 7), the diagonal, the RHS, and the x0 initial guess.
// ============================================================================================
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"

namespace cryo::conduction {

/// Outcome of assembly. When `earlyOut` is set the caller returns `solution` verbatim (the
/// fdm.ts early-return paths: no Robin faces, or all components excluded). Otherwise the
/// assembled fields describe an n-unknown SPD system A·x = b with A = diag − G·(neighbors).
struct AssembledSystem {
  // ---- early-out (mirrors the fdm.ts early `return` before the solve) ----
  bool earlyOut{false};
  ConductionSolution solution;  ///< valid iff earlyOut.

  // ---- assembled system (valid iff !earlyOut) ----
  int64_t n{0};                        ///< number of active unknowns.
  double G{0.0};                       ///< off-diagonal conductance k·dx (one scalar).
  std::vector<double> diag;            ///< length n; G·deg + ΣhA (> 0).
  std::vector<double> b;               ///< length n; Neumann + Robin hAT.
  std::vector<int32_t> nbTable;        ///< length 6n; active neighbor idx, −1 sentinel.
  std::vector<double> x0;              ///< length n; initial guess (constant field + warm start).

  // ---- scatter-back + bookkeeping ----
  std::vector<int32_t> active;         ///< length total; active idx per grid cell, −1 if none.
  int64_t excludedSolidCells{0};
  double excludedPower{0.0};
};

/// Assemble the system from `problem`. Never throws for malformed BCs; mirrors fdm.ts guards.
AssembledSystem assemble(const ConductionProblem& problem);

}  // namespace cryo::conduction
