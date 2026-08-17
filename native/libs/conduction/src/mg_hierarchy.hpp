// ============================================================================================
// mg_hierarchy.hpp — host-side geometric-multigrid hierarchy over the ASSEMBLED graph
// (docs/design/gpu-multigrid-preconditioner.md §2–3). GPU-preconditioner support only: the
// CPU engine never reads any of this, and nothing here touches assemble.cpp or the
// AssemblyCache — the hierarchy is a pure function of (grid dims, active map, nbTable), built
// by the GPU backend per topology snapshot. (This SUPERSEDES the earlier plan phrasing "coarse
// hierarchy in AssemblyTopology": the hierarchy deliberately lives OUTSIDE the assembly
// snapshot so the cpu::conduction_assembly_cache byte-identity gate cannot see it.)
// R5 (perf): the GPU backend caches the built hierarchy keyed on the topology snapshot's
// identity (the same A.nbTable pointer AssemblyCache aliases out of its topo_), SEPARATELY from
// its DeviceArena — a topology-cache hit therefore USUALLY implies a hierarchy-cache hit even
// across an arena rebuild that had nothing to do with the topology, EXCEPT two rare, byte-
// neutral, perf-only cases (an uncacheable-problem interleave; a first-ever build whose arena
// failed before reaching the hierarchy step) documented precisely on cg_gpu.hpp's
// mgHierarchyCache_ — see there before assuming this cache never misses on a topology hit.
//
// Coarsening is masked FULL 2×2×2 (all axes halve — the design-review outcome: x/y-only
// semi-coarsening makes coarse operators progressively z-dominant, w_z/w_xy = 2^l, and pushes
// the coarse-invisible x/y-oscillatory modes toward 0 where a shared smoothing interval
// misses them; full coarsening keeps every level isotropic, the worst coarse-invisible mode
// stays at λ = 2/3, and one smoothing interval serves all levels). A coarse cell is active
// iff ≥ 1 of its ≤ 8 fine children is active; renumbering is ascending coarse cell id (the
// assembly's own convention). With piecewise-constant transfers (R = child-sum, P = injection)
// the Galerkin coarse operator stays in the family diag − (G·mult)·adjacency:
//   off-diag_l(I,J) = −G · mult_l(I,J)   mult_l = number of FINE (level-0) edges between the
//                                        two level-l aggregates (mult is ADDITIVE under
//                                        Galerkin; bound 4^l per face)
//   diag_l(I)       = Σ_{children} diag_{l−1} − 2·G·intMult_l(I)
//   intMult_l(I)    = Σ of mult_{l−1} over edges BETWEEN I's level-(l−1) children
//                     (bound 12·4^{l−1}) — explicitly NOT "all fine edges internal to the
//                     aggregate": the recursion telescopes so that each level subtracts only
//                     the newly-internalized interfaces. Unrolled, diag_l(I) equals the direct
//                     Galerkin value Σ_{fine i∈I} diag_0(i) − 2·G·(all fine edges internal to
//                     I) — the unit suite checks BOTH forms against a dense PᵀAP.
// mult/intMult are integer-valued (stored f64, exact) and PURE TOPOLOGY; only diag carries
// per-solve values and is restricted ON DEVICE (mg_diag_restrict). Every loop below runs in
// fixed ascending order — two builds over the same inputs are byte-identical.
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

namespace cryo::conduction {

// Coarsening stops when a level has ≤ kMgMinCoarseN unknowns or kMgMaxLevels is reached
// (counting the fine level). Compile-time constants ⇒ the level count is a pure function of
// the topology (the mg dev grammar's l=/nmin= knobs only CAP/raise these, latched at backend
// construction).
//
// THE FLOOR IS ALSO THE ENGAGEMENT POLICY (frozen 2026-08-14 from the 0.5 mm coupled sweep;
// see docs/design/gpu-multigrid-preconditioner.md §12). 30000 is far above what a "stop
// coarsening, the coarse solve is cheap enough" threshold would need — it is chosen so that MG
// engages ONLY where it demonstrably wins. At 0.5 mm coupled (n ≈ 1.5 M) it yields c = 2
// (1.5 M → ~187 k → ~23 k) and 21.19 s → 13.14 s; below it, every small solve — the parity
// fixtures, the 1 mm ladder, the determinism rigs — falls into the DEGENERATE branch and runs
// the proven Chebyshev path byte-for-byte, so no small-problem regression and no parity-margin
// movement is possible by construction. Raising the floor is how the sweep and the gates
// control the achieved depth; lowering it re-exposes small problems to the V-cycle.
inline constexpr int64_t kMgMinCoarseN = 30000;
inline constexpr int kMgMaxLevels = 4;

/// One level of the hierarchy. Level 0 (the fine level) carries only n/dims/parent — its
/// nbTable lives in the AssembledSystem (device binding NB) and its edge weights are uniform
/// G (level-0 smoothing reuses the unweighted #40 kernels; no mult array of ones is ever
/// materialized).
struct MgLevel {
  int64_t n{0};
  int64_t nx{0}, ny{0}, nz{0};   ///< this level's grid dims (all axes halve per level).

  /// 6·n active neighbor indices (−1 sentinel), fixed −x/+x/−y/+y/−z/+z order. An entry is
  /// set ONLY where the Galerkin coupling is nonzero (mult > 0) — coarse blocks that are
  /// grid-adjacent but share no fine edge (void interfaces) correctly stay −1. Blocks are
  /// contiguous 2-intervals in every axis, so every crossing edge lands in one of the six
  /// axis neighbors — no corner fill-in, the 6-slot table is closed at every level. Empty at
  /// level 0 (aliases the assembly's nbTable).
  std::vector<int32_t> nbTable;
  /// 6·n integer-valued edge multiplicities (kernel weight = G·mult). Empty at level 0.
  std::vector<double> mult;
  /// 8·n child indices into level l−1 (−1 sentinel), fixed slot order
  /// (di,dj,dk): slot = di + 2·dj + 4·dk. Empty at level 0.
  std::vector<int32_t> childTable;
  /// n sums of level-(l−1) multiplicities over edges between this block's children (see the
  /// header note — the telescoping term of the diag recursion). Empty at level 0.
  std::vector<double> intMult;
  /// n parent indices into level l+1 (every active cell's block is active ⇒ never −1).
  /// Empty at the coarsest level.
  std::vector<int32_t> parent;
};

struct MgHierarchy {
  std::vector<MgLevel> levels;  ///< [0] = fine; size ≥ 1. size == 1 ⇔ no coarsening possible
                                ///< (the DEGENERATE case: the GPU backend then records the
                                ///< plain Chebyshev PRECOND-APPLY and allocates NO MG pools).
};

/// Build the hierarchy from the fine grid: `activeGrid` is the assembly's full-grid
/// cell → active-index map (length nx·ny·nz, −1 = inactive), `nbTable0` its 6·n neighbor
/// table, `n0` the active count. Deterministic; never throws; n0 == 0 yields a single empty
/// level 0. Production callers use the latched thresholds (defaults below) so the level count
/// stays a pure function of (topology, construction-time env); tests pass small ones to
/// exercise deep coarsening on tiny grids.
MgHierarchy buildMgHierarchy(int64_t nx, int64_t ny, int64_t nz,
                             const std::vector<int32_t>& activeGrid,
                             const std::vector<int32_t>& nbTable0, int64_t n0,
                             int64_t minCoarseN = kMgMinCoarseN,
                             int maxLevels = kMgMaxLevels);

}  // namespace cryo::conduction
