// ============================================================================================
// assemble.hpp — the assembled linear system produced from a ConductionProblem, plus the
// active-cell mapping needed to scatter the solution back onto the full grid.
//
// Assembly is a verbatim-semantics port of the fdm.ts front half of solveConduction:
// per-cell Robin accumulation, connected-component exclusion, active renumbering, the neighbor
// table (6 per cell, −1 sentinel, fixed −x/+x/−y/+y/−z/+z order matching CG_KERNELS.md
// binding 7), the diagonal, the RHS, and the x0 initial guess.
//
// TOPOLOGY/VALUE split (perf, byte-neutral): assembly factors into a TOPOLOGY half (connected
// components, active numbering, per-cell degree, neighbor table) that depends only on the grid
// shape, the solid mask, and WHICH cells carry Robin coupling — and a VALUE half (diag, b, x0,
// excludedPower) that also reads the Robin h/Tf magnitudes, the Neumann loads, the E9 mass
// term, and the warm-start field. A coupled solve-for run issues ~100 conduction solves whose
// topology is identical (only h/Tf, the die power, and the warm start move between Picard
// rungs), so AssemblyCache below reuses the topology half across solves. Both halves preserve
// the original per-cell FP accumulation order (see assemble.cpp), so the produced system — and
// therefore every solver result — is byte-identical with or without the cache.
// ============================================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"

namespace cryo::conduction {

/// Outcome of assembly. When `earlyOut` is set the caller returns `solution` verbatim (the
/// fdm.ts early-return paths: no Robin faces, or all components excluded). Otherwise the
/// assembled fields describe an n-unknown SPD system A·x = b with A = diag − G·(neighbors).
///
/// `nbTable` and `active` are immutable and shared with the AssemblyCache topology snapshot
/// (never mutated after assembly — a cache hit aliases them instead of copying ~50 MB).
struct AssembledSystem {
  // ---- early-out (mirrors the fdm.ts early `return` before the solve) ----
  bool earlyOut{false};
  ConductionSolution solution;  ///< valid iff earlyOut.

  // ---- assembled system (valid iff !earlyOut) ----
  int64_t n{0};                        ///< number of active unknowns.
  double G{0.0};                       ///< off-diagonal conductance k·dx (one scalar).
  /// E13/P1 (D-E13-6): per-face conductances, 6n in nbTable order; EMPTY ⇔ the scalar-G operator
  /// (the verbatim original). Non-empty ⇒ A = diag − Σ_f Gf·(neighbor), diag = Σ_f Gf + ΣhA (+ mC),
  /// and G is unused by the fine operator. Only the two FINE operators (CPU applyA, the GPU
  /// stencil) consume it; the MG/Chebyshev hierarchy stays on the scalar topology as the
  /// preconditioner.
  std::vector<double> Gf;
  /// E13/P1: the SCALAR-family diagonal G·deg + ΣhA (+ mC), length n, present IFF Gf is. The
  /// GPU lane feeds it (with SCAL[6] = G) to the MG/Chebyshev/Jacobi PRECONDITIONER so that
  /// machinery stays on the exact scalar operator — every coarse diagonal stays positive even when
  /// a TIM face makes some Gf ≪ G. The fine kernels read the true `diag`. Unused on the CPU.
  std::vector<double> diagScalar;
  std::vector<double> diag;            ///< length n; G·deg + ΣhA (> 0).
  std::vector<double> b;               ///< length n; Neumann + Robin hAT.
  std::shared_ptr<const std::vector<int32_t>> nbTable;  ///< 6n; active neighbor idx, −1 none.
  std::vector<double> x0;              ///< length n; initial guess (constant field + warm start).

  // ---- scatter-back + bookkeeping ----
  std::shared_ptr<const std::vector<int32_t>> active;  ///< total; active idx per cell, −1 none.
  int64_t excludedSolidCells{0};
  double excludedPower{0.0};
};

/// Assemble the system from `problem`. Never throws for malformed BCs; mirrors fdm.ts guards.
AssembledSystem assemble(const ConductionProblem& problem);

/// Internal topology snapshot (defined in assemble.cpp).
struct AssemblyTopology;

/// Single-entry, thread-safe topology reuse across solves on one backend instance.
///
/// assemble() here returns the byte-identical AssembledSystem the free function produces; when
/// the grid shape, solid mask, and Robin cell set (including which faces carry h·area == 0 —
/// the product, so underflowed subnormal h keys like h == 0) match the previous solve, the
/// O(total)-grid topology passes (flood fill, renumbering, neighbor table) are skipped and
/// only the O(n + faces) value half runs. Any Robin face with a
/// negative or non-finite h makes the problem uncacheable (component exclusion sums become
/// sign-dependent) — such solves fall through to a full assembly and never populate the cache.
///
/// The snapshot ALIASES the caller's solid mask (a frozen shared buffer) instead of copying it,
/// so the key test is identity-first: a producer that re-offers the same buffer — a transient
/// march, a warm-started ladder — is matched by one pointer compare instead of an O(total) byte
/// scan, and one that rebuilds its mask each solve still gets the exact content compare and
/// therefore its exact previous verdict. See topologyMatches in assemble.cpp.
///
/// Thread safety: the stored snapshot swaps under a mutex; the topology/value computation runs
/// outside it. Concurrent callers with differing topologies at worst rebuild redundantly —
/// results are unaffected.
class AssemblyCache {
 public:
  AssembledSystem assemble(const ConductionProblem& problem);
  /// E19 no-cap: host bytes the stored snapshot keeps alive (0 when empty).
  std::uint64_t retainedBytes() const;
  /// E19 no-cap: drop the stored snapshot; the next assemble() builds the topology again.
  void clear();

 private:
  mutable std::mutex mu_;
  std::shared_ptr<const AssemblyTopology> topo_;
};

}  // namespace cryo::conduction
