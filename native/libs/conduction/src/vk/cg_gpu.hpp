// ============================================================================================
// vk/cg_gpu.hpp — the N1.3 chunked GPU PCG engine (D-N6) behind the ConductionBackend surface.
//
// Implements CG_KERNELS.md exactly: one kNumBindings-binding descriptor set written once per
// arena, host SCAL init (CG scalars + the Chebyshev coefficient runs), the documented init
// sequence (cg_scalar mode 2 rotate), a PRE-RECORDED K = 50-iteration command buffer
// resubmitted between 8-byte SCAL[rr] readbacks, fixed dispatch shapes (1024×256
// elementwise/partials, 1 workgroup cg_dot2, 1×1 cg_scalar), and the final cg_true_residual
// honest-report pass. The preconditioner is LATCHED at construction, so the iterate sequence
// stays a pure function of (problem inputs, construction-time env):
//   * DEFAULT (2026-08-14): the geometric-multigrid V-cycle at the frozen ν=1/α_s=4/ν_c=12/
//     α_c=200 constants over a hierarchy that only forms above kMgMinCoarseN = 30000 unknowns
//     — see CG_KERNELS.md's multigrid section and docs/design/gpu-multigrid-preconditioner.md;
//   * DEGENERATE mg (a problem too small to coarsen) records the Chebyshev apply below —
//     which is also what every small solve, parity fixture and determinism rig runs;
//   * CRYO_GPU_PRECOND=cheb — the #40 Chebyshev–Jacobi k=3/α=30 path, the rollback reference;
//   * CRYO_GPU_PRECOND=jacobi — the original fused Jacobi apply, the A/B reference.
//
// Convergence semantics vs the CPU engine (cg_cpu.cpp) — DOCUMENTED QUANTIZATION:
//   * The exit formula is the CPU's: relRes = sqrt(r·r)/‖b‖ ≤ tolerance, with ‖b‖ computed
//     host-side by the SAME fixed-256-block + binary-tree reduction shape the CPU uses.
//   * The test runs ONLY at chunk boundaries (determinism invariant 3). Since R3 (2026-08-15)
//     the boundary spacing follows the TWO-TIER deterministic schedule: FINE chunks of
//     kFineChunkIterations = 10 while fewer than kFinePhaseIterations = 50 iterations have
//     executed, COARSE chunks of kChunkIterations = 50 thereafter — so the boundary set is
//     {10, 20, 30, 40, 50, 100, 150, …}, a strict superset of the old multiples-of-50 set.
//     The schedule is a pure function of (executed-iteration count, the CRYO_GPU_CHUNK
//     construction latch); it reads NO device data. Consequence (the PROVABLE form): the
//     executed count NEVER EXCEEDS the pre-R3 count, and EQUALS it — byte-identical T —
//     whenever no ADDED boundary (10..40) satisfies an exit test and maxIterations > 50. The
//     added boundaries run the same exit tests the old ones did, so a solve can legitimately
//     leave earlier than it used to in three ways: (i) the common case, true convergence
//     within the fine phase (the warm-started-probe population — its T moves within the
//     cross-backend tolerance bands); (ii) a BELOW-TOLERANCE DIP of the recursive chunk rr at
//     an added boundary (CG's recursive residual is not monotone; such an exit reports ok with
//     the honest true residual possibly above tolerance, exactly as a dip at an old boundary
//     always could); (iii) non-finite breakdown now detected at the first fine boundary
//     instead of iteration 50. EDGE: maxIterations ∈ [1, 50] caps the fine phase at
//     10·ceil(max/10) instead of the old single 50-chunk overshoot, so a run that previously
//     converged inside its cap overshoot can now honestly report ok=false at the cap — closer
//     to the CPU engine's per-iteration cap semantics; documented, not special-cased.
//     CRYO_GPU_CHUNK=uniform latches the pre-R3 single-K=50 schedule (the rollback/A-B
//     reference, the CRYO_GPU_PRECOND=cheb precedent). The SOLUTION gate is toleranced
//     (|ΔT|∞, Rjc); the iteration count is report-only for the GPU path.
//   * sol.residual is the HONEST true residual ‖b−A·x‖/‖b‖ from cg_true_residual (contract
//     "final" step), not the recursive CG residual the CPU engine reports. Both satisfy the
//     tolerance at convergence.
//   * residualHistory holds CHUNK-BOUNDARY values only (init + one entry per chunk, in
//     schedule order — non-uniform spacing under the two-tier schedule), by construction —
//     per-iteration residuals never leave the device.
// ============================================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "../assemble.hpp"
#include "../mg_hierarchy.hpp"
#include "context.hpp"
#include "cryo/conduction.hpp"
#include "cryo/conduction_memory.hpp"

namespace cryo::conduction {

// Opaque in conduction.hpp; concrete here. Keeps the device-resident solution vector (and the
// context that owns it) alive after a solve for the future N4.4 device-side publish path.
struct GpuFieldHandle {
  std::shared_ptr<vk::CgContext> context;  ///< owning context (device outlives the buffer).
  vk::GpuBuffer x;                         ///< device-resident solution, double[n].
  int64_t n{0};                            ///< active unknown count.
  /// Full-grid cell → active index (−1 = none). Shared with the assembly topology cache.
  std::shared_ptr<const std::vector<int32_t>> active;
  ~GpuFieldHandle();
  GpuFieldHandle() = default;
  GpuFieldHandle(const GpuFieldHandle&) = delete;
  GpuFieldHandle& operator=(const GpuFieldHandle&) = delete;
};

namespace vk {

// Chunk protocol constants (CG_KERNELS.md / D-N6 + the R3 two-tier schedule, 2026-08-15).
// kChunkIterations is the COARSE chunk — the pre-R3 constant, unchanged, still what the
// improvement pins and the uniform rollback schedule are stated in. kFineChunkIterations is
// the FINE chunk used while fewer than kFinePhaseIterations iterations have executed; both are
// compiled defaults of the CRYO_GPU_CHUNK construction latch (grammar in makeGpuBackend). The
// kMin/kMax bounds cap the dev grammar exactly as kChebMaxDegree/kMgMaxNuC cap theirs, and the
// grammar ADDITIONALLY requires fine | kChunkIterations and prefix ≡ 0 (mod kChunkIterations)
// — the divisibility pair that keeps every admitted configuration inside the boundary-superset
// guarantee (a non-divisor fine skips the old boundaries; a prefix that is not a multiple of
// 50 offsets every coarse boundary after it, and can even RAISE the executed count above
// uniform's). Anything else is a rejected latch, never a clamp. The compiled defaults satisfy
// both by construction (10 | 50, 50 ≡ 0).
inline constexpr int64_t kChunkIterations = 50;
inline constexpr int64_t kFineChunkIterations = 10;
inline constexpr int64_t kFinePhaseIterations = 50;
inline constexpr int64_t kMinFineChunkIterations = 2;
inline constexpr int64_t kMaxFinePhaseIterations = 1000;

// Compiled Chebyshev–Jacobi defaults, frozen 2026-08-13 from the k×α tuning sweep (rationale
// + sweep summary above fillChebCoefficients in cg_gpu.cpp). Superseded as the DEFAULT by the
// multigrid V-cycle below on 2026-08-14, but still load-bearing: these are the constants
// `CRYO_GPU_PRECOND=cheb` selects AND the ones every DEGENERATE multigrid arena records.
// kChebMaxDegree bounds the CRYO_GPU_PRECOND dev grammar and is statically tied to the SCAL
// layout's base-7 region (static_assert next to kScalBytes in cg_gpu.cpp) — raise BOTH or
// neither.
inline constexpr int kChebDegree = 3;
inline constexpr double kChebLambdaMax = 2.0;
inline constexpr double kChebAlpha = 30.0;
inline constexpr int kChebMaxDegree = 4;

// Compiled geometric-multigrid defaults — the DEFAULT preconditioner since 2026-08-14
// (docs/design/gpu-multigrid-preconditioner.md §4 for the math, §12 for the sweep that froze
// these). SMOOTHING levels 0..c−1 run a fixed-count Chebyshev polynomial of degree ν = kMgNu
// over [λmax/α_s, λmax] with λmax = 2 exact at EVERY level (design §3(c) — the Gershgorin
// bound is estimation-free and level-independent under full coarsening), α_s = kMgAlphaS. The
// COARSEST level runs its own WIDE-interval run (α_c = kMgAlphaC, degree ν_c = kMgNuC): there
// the polynomial is an approximate inverse, not a smoother, and widening the interval buys an
// order of magnitude more low-mode removal for the same dispatch count. kMgMaxNu/kMgMaxNuC
// bound the CRYO_GPU_PRECOND "mg:" dev grammar and are statically tied to the 48-double SCAL
// layout (static_assert next to kScalBytes in cg_gpu.cpp) — raise BOTH or neither.
//
// ν = 1 won the 0.5 mm coupled sweep outright (13.14 s vs 14.99 s at ν = 2 and 16.99 s at
// ν = 3): with unsmoothed aggregation the extra pre/post dispatches cost more traffic than the
// iteration count they buy back, so the cheapest V-cycle that still converges is the fastest.
// The coarsening FLOOR that decides where MG engages at all lives with the hierarchy
// (kMgMinCoarseN in mg_hierarchy.hpp) — see the policy note there.
inline constexpr int kMgNu = 1;
inline constexpr int kMgNuC = 12;
inline constexpr int kMgMaxNu = 3;
inline constexpr int kMgMaxNuC = 16;
inline constexpr double kMgAlphaS = 4.0;
inline constexpr double kMgAlphaC = 200.0;

/// Perf/diagnostic surface for the gpu ctests. GPU times come from the 2-slot timestamp query
/// pool written at chunk start/end (absent on queues without timestamp support — chunkMs then
/// stays empty; the math is identical either way).
struct GpuSolveStats {
  int64_t chunks{0};             ///< chunks submitted (excludes init/final passes).
  int64_t iterations{0};         ///< chunk-quantized iteration count (== Σ chunkIters).
  /// GPU milliseconds per chunk, submission order; a coarse chunk split for a solve monitor
  /// (setSolveMonitor) has one entry, the sum of its sub-submissions.
  std::vector<double> chunkMs;
  /// Iterations per submitted chunk, submission order — ALWAYS filled, size() == chunks.
  /// Under the default two-tier schedule the entries are kFineChunkIterations for the fine
  /// prefix and kChunkIterations after it; under CRYO_GPU_CHUNK=uniform every entry is
  /// kChunkIterations. NOT index-parallel with chunkMs in general: chunkMs is empty on queues
  /// without timestamp support and silently SKIPS any chunk whose query readback fails
  /// mid-solve, so chunkMs.size() <= chunkIters.size() and a consumer pairing them (the perf
  /// gate divides each chunk's ms by its own iteration count) must treat equal sizes as the
  /// precondition, not an invariant.
  std::vector<int64_t> chunkIters;
  /// Non-empty ⇔ the SOLVE succeeded but the device-to-device copy publishing lastField()
  /// failed (allocation/begin/submit — e.g. VRAM pressure from a coexisting windowed device),
  /// so lastField() is nullptr for this solve. The solution itself is unaffected. Before the
  /// arena rework the publish was a non-fallible ownership transfer; the copy made it fallible,
  /// and this field keeps that failure observable instead of silent.
  std::string fieldPublishError;

  // ---- multigrid shape (design §9: the hierarchy is a GATED FACT, not prose) ----------------
  /// ACHIEVED coarse-level count c of the arena that ran this solve. 0 for jacobi/cheb AND for
  /// a latched `mg` that degenerated (no coarsening possible ⇒ the plain Chebyshev apply runs).
  int mgLevels{0};
  /// Per-level unknown counts INCLUDING level 0, so size() == mgLevels + 1 whenever the
  /// V-cycle actually ran. Empty for every non-multigrid (or degenerate) arena.
  std::vector<int64_t> mgLevelN;
  /// Dispatches in ONE recorded PRECOND-APPLY — the work-shape pin (iteration counts alone are
  /// gameable by more smoothing). Counted WHILE RECORDING, so it reports the sequence that is
  /// actually replayed: jacobi = 1, cheb = degree + 1 (init + (k−1) steps + cg_cheb_dot1),
  /// mg = c·(2ν+3) + ν_c + 1 (design §7's closed form, asserted against the count at record).
  int64_t precondDispatchesPerIteration{0};
};

/// The concrete GPU backend. Create via makeGpuBackend(); use through ConductionBackend or
/// directly (the gpu ctests need lastStats(), and the R5 hierarchy-cache tests need
/// mgHierarchyBuildCount()/forceArenaTeardownForTest()).
class GpuBackend final : public ConductionBackend {
 public:
  ~GpuBackend() override;

  /// solve(): assembly is IDENTICAL to the CPU path (assemble.cpp — the same nbTable/diag/b);
  /// only the PCG loop runs on the device. threadCount is accepted for interface parity and
  /// steers only the CPU-fallback path taken on an internal device failure.
  ConductionSolution solve(const ConductionProblem& problem, int threadCount = 0) override;

  const char* kind() const override { return "gpu"; }
  /// Discloses per-solve degradation: after a solve that fell back to the CPU engine the line
  /// names it (fallbackReason_ reflects the LAST solve — cleared at solve() entry). Always
  /// names the latched preconditioner mode (audit trail for the CRYO_GPU_PRECOND latch) and
  /// the latched chunk schedule (the CRYO_GPU_CHUNK latch — R3's audit trail).
  std::string describe() const override {
    const std::string base = fallbackReason_.empty()
               ? "gpu — " + ctx_->deviceName()
               : "cpu (degraded from gpu — " + ctx_->deviceName() + "): " + fallbackReason_;
    return base + " [precond=" + precondDesc_ + degenerateNote_ + "] [chunk=" + chunkDesc_ + "]";
  }
  const std::string& fallbackReason() const override { return fallbackReason_; }
  std::shared_ptr<GpuFieldHandle> lastField() const override { return lastField_; }
  std::shared_ptr<adaptive::DiffusionExecutionBackend> adaptiveExecution() override;

  const GpuSolveStats& lastStats() const { return stats_; }
  const CgContext& context() const { return *ctx_; }

  /// R5 diagnostic-only counter: how many times THIS backend has actually invoked
  /// buildMgHierarchy() (mg_hierarchy.hpp), as opposed to reusing mgHierarchyCache_ on a
  /// same-topology hit. Never read by production code and never touches the iterate sequence —
  /// it exists so the cache-hit tests can assert "reused, not rebuilt" by counting instead of
  /// timing. Persists across solves (unlike GpuSolveStats, which solve() resets every call): it
  /// counts backend-lifetime builds, matching mgHierarchyCache_'s own backend-lifetime scope.
  int64_t mgHierarchyBuildCount() const { return mgHierarchyBuilds_; }

  /// Test-only: tears the DeviceArena down exactly like destroyArena() does after an internal
  /// device failure (see DeviceArena's doc comment and solve()'s catch path), WITHOUT touching
  /// asmCache_ or the hierarchy cache below — so a test can force the "arena rebuilt, topology
  /// unchanged" scenario the R5 hierarchy cache exists for. No production caller needs this:
  /// every real teardown site already reaches destroyArena() as part of a larger failure path.
  void forceArenaTeardownForTest() { destroyArena(); }

  // ---- E19 no-cap: the Uniform GPU buffer guard ----------------------------------------------
  /// ensureArena() checks the planned arena (memory::uniformGpuBuffers) against these limits and
  /// the host headroom BEFORE it allocates, and the multigrid pools again once the hierarchy is
  /// known. A miss is a fallback, never a refusal: the solve finishes on the CPU and
  /// fallbackReason() names the buffer and the limit.
  void setHostHeadroom(std::optional<std::uint64_t> bytes) override { hostHeadroom_ = bytes; }
  /// Host bytes held from earlier solves: the assembly topology cache, the host staging, the
  /// multigrid hierarchies (the cache and the arena's copy) and, on a unified device, the
  /// arena's device buffers and the published field.
  std::uint64_t retainedHostBytes() const override;
  /// Destroys the arena, the assembly and hierarchy caches and the published field.
  void releaseRetained() override;
  /// E19 run window: the monitor of later solves (conduction.hpp SolveIteration). solve() polls
  /// it once after assembly; solveOnDevice() polls it once after ensureArena(), reports
  /// iteration 0 after the initial residual and then each chunk boundary, every report right
  /// after residualHistory grows and before the exit tests; the internal-failure CPU fallback
  /// passes it on. Never called while a command buffer is pending or being recorded.
  /// While a monitor is installed and the fine chunk CB exists (two-tier latch, non-zero
  /// prefix), each COARSE chunk is submitted as kChunkIterations / fineK_ fine sub-chunks and
  /// the monitor also gets a report after each of them but the last (iterations 60, 70, 80, 90
  /// under the defaults): no exit test runs there and residualHistory does not grow, so such a
  /// report can show a residual at or below the tolerance before the solve ends. T, the
  /// iteration count, residualHistory and lastStats() (one chunkIters entry and one chunkMs
  /// entry, the sum of its sub-submissions, per coarse chunk) are those of an unmonitored solve.
  void setSolveMonitor(SolveMonitor monitor) override { monitor_ = std::move(monitor); }
  /// Diagnostic only: chunk command buffers submitted over this backend's life (a split coarse
  /// chunk counts each of its sub-submissions). The tests read it to see that a solve without a
  /// monitor is never split and that a cancel submits nothing more.
  int64_t chunkSubmitCount() const { return chunkSubmits_; }
  /// The limits the guard reads: the device's own, unless lowered for a test.
  const memory::DeviceLimits& deviceLimits() const { return limits_; }
  /// Test seam: the guard reads the element-wise minimum of `limits` and the device's real
  /// limits (unified: both must say so), so a test can lower a limit but never raise one. Tears
  /// the arena down, so the next solve is checked against the new limits.
  void setDeviceLimitsForTesting(const memory::DeviceLimits& limits);
  /// Diagnostic only: buffers ensureArena() has created over this backend's life. A guard miss
  /// creates none, which is how the tests see that the check runs before any allocation.
  int64_t arenaBufferCreateCount() const { return arenaBufferCreates_; }

 private:
  friend std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir,
                                                     const std::string& preferredDeviceId);
  explicit GpuBackend(std::shared_ptr<CgContext> ctx);

  // Device-side PCG per CG_KERNELS.md. false = device-level failure (reason set) → caller
  // falls back to the CPU engine for this solve (after destroyArena()). Throws only what the
  // solve monitor throws (SolveCancelled), which leaves the arena reusable, publishes no
  // field and never falls back.
  bool solveOnDevice(const AssembledSystem& A, const ConductionProblem& problem,
                     ConductionSolution& sol, std::string& reason);

  /// Device state persisted ACROSS solves of one assembly topology (byte-neutral perf; the
  /// coupled ladder issues ~100 same-topology solves per run). Everything here is a pure
  /// function of the topology snapshot: the kNumBindings device buffers, the staging arena
  /// (whose NB region is filled once — the 6n·int32 re-upload was the bulk of per-solve init),
  /// the descriptor set contents, and the four recorded command buffers. Per solve only the
  /// x0/diag/b/SCAL staging regions are rewritten and the same buffers resubmitted. X persists
  /// too: the published GpuFieldHandle receives a fresh device buffer via a device-to-device
  /// copy instead of taking X's ownership. `topoTag` pins the assembly snapshot (identity
  /// compare, ABA-safe because the tag keeps it alive). Torn down whenever solveOnDevice()
  /// reports failure — INCLUDING the host-side precondition/n-range/neighbor-table refusals
  /// that run before the arena is touched (unconditional clean-slate policy: those solves
  /// degrade to CPU and the next GPU attempt rebuilds; the corruption-tripwire case WANTS the
  /// teardown) — plus on topology/n change and at backend destruction. solve() calls were
  /// already externally serialized (the single descriptor set); the arena adds no new
  /// constraint.
  struct DeviceArena {
    std::shared_ptr<const std::vector<int32_t>> topoTag;  ///< the A.nbTable snapshot.
    int64_t n{0};
    GpuBuffer X, R, Z, P, Q, DIAG, B, NB, PART, SCAL;
    GpuBuffer CHEB;  ///< binding 10 — the Chebyshev recurrence's ping-pong partner of Z.
    GpuBuffer upStaging, rrStaging, xStaging;
    // ---- E13/P1 per-face fine operator (D-E13-6): GF (binding 21, 6n) + DIAGT (binding 22, n),
    // backed and written only on a per-face arena; both are per-solve VALUES staged after the
    // scalar regions. `gfActive` is part of the arena key (the recorded fine kernels differ).
    GpuBuffer GF, DIAGT;
    bool gfActive{false};

    // ---- multigrid (design §6) — POPULATED with the arena, keyed by the SAME topoTag, torn
    // down with it (destroyArena() resets this to an empty MgHierarchy{} along with everything
    // else). Present only when the `mg` mode is latched; `mgActive` additionally requires the
    // hierarchy to have produced at least one coarse level (the degenerate rule of §2: c = 0
    // allocates NO pools and records the plain Chebyshev apply instead). R5: "populated", not
    // "built" — ensureArena() fills this either by calling buildMgHierarchy() or by copying
    // GpuBackend::mgHierarchyCache_ on a same-topology hit; either way the bytes are identical
    // (mgHierarchyCache_'s doc comment covers the cache itself).
    MgHierarchy mgHierarchy;
    /// Per-level ELEMENT base in the pools that span l ≥ 1 (MG_R/Z/T/DIAG/INTM, and ×6 for
    /// MG_NB/MG_MULT, ×8 for MG_CHILD — the kernels do that scaling). Indexed by level;
    /// entry [0] is unused (level 0 has no block there) and held at 0.
    std::vector<int64_t> offPool;
    /// Per-level ELEMENT base in MG_S, which spans ALL levels (it is the restriction source at
    /// level 0 too), so offS[0] = 0 and offS[l] = n₀ + offPool[l].
    std::vector<int64_t> offS;
    /// Per-level ELEMENT base in MG_PARENT, which spans l < c (level 0 has a block here but not
    /// in the pools above), so offParent[0] = 0. Entry [c] is unused.
    std::vector<int64_t> offParent;
    GpuBuffer MG_R, MG_Z, MG_T, MG_S, MG_DIAG, MG_NB, MG_MULT, MG_CHILD, MG_PARENT, MG_INTM;
    bool mgActive{false};  ///< mg latched AND c ≥ 1 ⇒ MG bindings backed, V-cycle recorded.
    /// Dispatches in the ONE recorded PRECOND-APPLY of this arena — counted at recording time
    /// and copied into GpuSolveStats per solve (the arena, not the solve, fixes the shape).
    int64_t precondDispatches{0};
    VkCommandBuffer initFullCb{VK_NULL_HANDLE};  ///< upload incl. NB — first solve of a topology.
    VkCommandBuffer initWarmCb{VK_NULL_HANDLE};  ///< upload excl. NB — subsequent solves.
    VkCommandBuffer chunkCb{VK_NULL_HANDLE};     ///< kChunkIterations (COARSE) per submit.
    /// R3: the FINE chunk — the identical per-iteration sequence recorded fineK_ times instead
    /// of kChunkIterations. Recorded only when the latched schedule can ever submit it
    /// (two-tier with a non-zero prefix); VK_NULL_HANDLE under CRYO_GPU_CHUNK=uniform, so the
    /// rollback schedule pays zero recording/memory cost. ~20 % of chunkCb's recording size.
    VkCommandBuffer chunkFineCb{VK_NULL_HANDLE};
    VkCommandBuffer finalCb{VK_NULL_HANDLE};
    VkCommandBuffer copyCb{VK_NULL_HANDLE};      ///< re-recorded per publishField.
    bool valid{false};
  };
  /// Build iff tag/n moved. Takes the problem because the multigrid hierarchy is a function of
  /// the GRID DIMS as well as the assembled graph (design §2 coarsens the grid, not the graph
  /// numbering) — the arena is the hierarchy's OWNER for the life of the arena (ar.mgHierarchy
  /// is what recordPrecondApply reads), but not its only source: a rebuild first consults
  /// mgHierarchyCache_ below, which can outlive several arena rebuilds of the same topology.
  bool ensureArena(const AssembledSystem& A, const ConductionProblem& problem,
                   std::string& reason);
  void destroyArena();

  std::shared_ptr<CgContext> ctx_;
  VkDescriptorSet descriptorSet_{VK_NULL_HANDLE};  // allocated once; rewritten per arena build.
  std::string fallbackReason_;
  std::shared_ptr<GpuFieldHandle> lastField_;
  AssemblyCache asmCache_;  ///< topology reuse across this backend's solves (byte-neutral).
  DeviceArena arena_;
  bool arenaFreshlyBuilt_{false};  ///< this solve must use initFullCb (NB not yet uploaded).

  /// R5 perf: the multigrid hierarchy cache, kept SEPARATE from DeviceArena on purpose.
  /// buildMgHierarchy() measured 79.02 ms median (10 reps, standalone -O3 harness against this
  /// exact function) at n=1,481,040 — a slab sized to reproduce the task's original profiling
  /// point (1,484,800 active cells; that original figure, 78.7 ms, came from an ad hoc fixture
  /// that was never committed, so it is not independently reproducible — cite the harness figure
  /// above instead). It is a pure function of (grid dims, active map, nbTable, mgMinCoarseN_,
  /// mgLevelCap_) alone — see mg_hierarchy.hpp — so it must not be recomputed just because
  /// DeviceArena was torn down for a reason that had nothing to do with the topology (a solve-
  /// time device failure, a buffer-allocation failure — destroyArena()'s callers in solve() and
  /// ensureArena() itself tear the WHOLE arena down, hierarchy included, for exactly those
  /// reasons). Keyed EXACTLY like DeviceArena::topoTag: A.nbTable's identity — the same aliased
  /// pointer AssemblyCache hands back on every hit of ITS topology cache, whether that hit
  /// matched by pointer or by content (assemble.cpp's topologyMatches).
  ///
  /// PRECISE GUARANTEE (adversarial review 2026-08-15 — "a topology-cache hit always implies a
  /// hierarchy-cache hit" was an overclaim, falsifiable two ways): a topology-cache hit implies
  /// a hierarchy-cache hit PROVIDED this exact topology object is still the one this cache last
  /// tagged. Two reachable cases where that proviso fails, both byte-neutral and perf-only
  /// (rebuild produces identical bytes; only the rebuild COUNT moves):
  ///   (a) UNCACHEABLE INTERLEAVE — AssemblyCache never retains a topology built from a
  ///       negative/NaN-h problem (assemble.cpp: cacheable=false ⇒ topo_ is left unchanged), but
  ///       every hierarchy-cache MISS here retags unconditionally. Solving cacheable problem P,
  ///       then uncacheable problem U, then P again: AssemblyCache still HITS on P (topo_ was
  ///       never overwritten by U), handing back P's original nbTable — but U's solve retagged
  ///       this cache to U in between, so the P resolve is a hierarchy-cache MISS despite the
  ///       topology-cache HIT. A wider (multi-entry) cache would close this but would multiply
  ///       the memory cost below for a rare, purely-perf edge case — not worth it here.
  ///   (b) FIRST-BUILD ALLOCATION FAILURE — ensureArena's buffer-allocation calls run BEFORE the
  ///       MG hierarchy block; if one fails on a topology's first-ever arena build, destroyArena()
  ///       runs having never reached buildMgHierarchy(), so nothing is cached yet. The retry
  ///       (same topology ⇒ topology-cache hit) is necessarily a hierarchy-cache MISS — there
  ///       is nothing to have hit.
  /// Single-entry, mirroring AssemblyCache's own one-slot design. mgMinCoarseN_/mgLevelCap_ are
  /// latched once at construction and never change for the life of this backend, so they are not
  /// part of the key; mgHierarchyTagN_ is redundant with the tag's identity (a given topology
  /// object always carries the same n — see assemble.cpp) but is checked anyway, matching
  /// DeviceArena::topoTag's own identity-AND-n check in ensureArena().
  ///
  /// MEMORY (adversarial review): this cache retains a SECOND full deep copy of the hierarchy
  /// for the backend's lifetime, on top of the arena's own ar.mgHierarchy copy — entry COUNT is
  /// tiny (one), but entry SIZE is not: ~20–35 MB at the coupled-benchmark scale above, and on
  /// the order of 0.5 GB if a 25.5 M-cell plate solve is ever run GPU+MG. A cache-MISS transiently
  /// peaks at a THIRD live copy (the old mgHierarchyCache_ entry is not released until the new
  /// std::make_shared construction below completes and the assignment retires the old
  /// shared_ptr). Accepted cost: it buys back a ~76 ms rebuild without touching DeviceArena's own
  /// (much larger) buffer lifetime, and it is exactly one hierarchy's worth of memory, not one
  /// per solve.
  std::shared_ptr<const std::vector<int32_t>> mgHierarchyTag_;
  int64_t mgHierarchyTagN_{0};
  std::shared_ptr<const MgHierarchy> mgHierarchyCache_;
  int64_t mgHierarchyBuilds_{0};  ///< diagnostic; see mgHierarchyBuildCount().

  /// Preconditioner mode, latched ONCE in makeGpuBackend() from CRYO_GPU_PRECOND ("jacobi" |
  /// "cheb" | "cheb:k=K,alpha=A" | "mg" | "mg:…") — arena recording reads only these members,
  /// so the iterate sequence stays a pure function of (problem inputs, construction-time env).
  /// In-class values mirror the compiled default (the multigrid V-cycle at the frozen constants
  /// above), so a hypothetical construction path that skipped the latch could not silently
  /// diverge from the documented default; makeGpuBackend() always overwrites them anyway.
  /// useCheb_ additionally selects what a DEGENERATE mg arena records, which is why it stays
  /// true under the mg default.
  bool useCheb_{true};
  int chebDegree_{kChebDegree};
  double chebAlpha_{kChebAlpha};
  /// Multigrid latch (grammar "mg" | "mg:l=L,nu=N,nuc=Nc,alphas=A,alphac=B,nmin=M"). When set,
  /// the recorded PRECOND-APPLY is the §7 V-cycle and useCheb_ is irrelevant — the recording
  /// dispatches on useMg_ FIRST. Level count stays a pure function of (topology, these latched
  /// thresholds): mgLevelCap_ CAPS the total level count, mgMinCoarseN_ is the coarsening floor.
  bool useMg_{true};
  int mgNu_{kMgNu};
  int mgNuC_{kMgNuC};
  double mgAlphaS_{kMgAlphaS};
  double mgAlphaC_{kMgAlphaC};
  int mgLevelCap_{kMgMaxLevels};
  int64_t mgMinCoarseN_{kMgMinCoarseN};
  /// describe() audit string for the LATCH. Set once at construction and never mutated
  /// afterwards; initializer == the compiled defaults above.
  std::string precondDesc_{"mg l<=4 nu=1 nuc=12 as=4 ac=200 nmin=30000"};
  /// R3 chunk-schedule latch, read ONCE in makeGpuBackend() from CRYO_GPU_CHUNK ("twotier" |
  /// "uniform" | "twotier:fine=F,prefix=P") — the CRYO_GPU_PRECOND pattern verbatim: the
  /// submit loop and arena recording read only these members, so the boundary set stays a pure
  /// function of (executed-iteration count, construction-time env). useTwoTier_ false ⇒ the
  /// pre-R3 uniform K=50 schedule (rollback/A-B reference); fineK_/finePrefix_ are the
  /// two-tier knobs at the compiled defaults unless the dev grammar overrides them. In-class
  /// values mirror the compiled default (two-tier at 10/50), the precond-latch precedent.
  bool useTwoTier_{true};
  int64_t fineK_{kFineChunkIterations};
  int64_t finePrefix_{kFinePhaseIterations};
  /// describe() audit string for the chunk latch. Set once at construction, never mutated;
  /// carries the "(ignored CRYO_GPU_CHUNK='…')" reject disclosure exactly like precondDesc_.
  std::string chunkDesc_{"twotier f=10 p=50"};
  /// describe() audit string for the ARENA, kept SEPARATE from precondDesc_ so the two never
  /// have to be spliced apart again. Empty except when a latched `mg` built a hierarchy with
  /// c = 0, where it carries " (degenerate c=0 -> cheb k=… a=…)". ensureArena() assigns it
  /// wholesale (set on a degenerate build, cleared on a coarsenable one), which is why
  /// precondDesc_ can stay immutable even though a rejected-env latch also appends its own
  /// "(ignored …)" text there — the two suffixes never interleave.
  ///
  /// SCOPE: this reflects the arena of the MOST RECENT solve. describe() called before any
  /// solve shows no note (no arena exists yet); on a backend that solves two different
  /// topologies it tracks the latter. The achieved non-degenerate shape is NOT put here — it
  /// rides in GpuSolveStats::mgLevels/mgLevelN, which is what the gates assert on.
  std::string degenerateNote_;
  GpuSolveStats stats_;
  /// E19 no-cap guard state: the device limits it reads (realDeviceLimits() unless a test lowered
  /// them), the host headroom of the next solve (setHostHeadroom), whether the last
  /// ensureArena() failed on the guard (solve() then also clears the hierarchy cache), and the
  /// diagnostic buffer count.
  memory::DeviceLimits limits_;
  std::optional<std::uint64_t> hostHeadroom_;
  bool guardMissed_{false};
  int64_t arenaBufferCreates_{0};
  SolveMonitor monitor_;  ///< E19 run window (setSolveMonitor); empty: no reports.
  int64_t chunkSubmits_{0};  ///< chunkSubmitCount(); diagnostic, never read by the solve.
  memory::DeviceLimits realDeviceLimits() const;
  std::mutex adaptiveExecutionMutex_;
  std::shared_ptr<adaptive::DiffusionExecutionBackend> adaptiveExecution_;
};

/// Try to stand up the GPU backend: OS-loader per-context dispatch (no volk — see context.hpp)
/// → instance → device pick (shaderFloat64 required) → pipelines from the committed SPIR-V.
/// nullptr + reason on ANY failure (never throws, never crashes) — the makeConductionBackend()
/// factory maps that to the CPU fallback.
std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir = {},
                                           const std::string& preferredDeviceId = {});

/// E19 no-cap: the bytes of the arena's one-shot multigrid topology upload staging
/// (MG_TOPO_STAGING) for poolN coarse unknowns and parentN parent entries; the guard checks it
/// once the hierarchy is known (gpu::cg_buffer_guard reads it too).
std::uint64_t mgTopoStagingBytes(std::uint64_t poolN, std::uint64_t parentN);

}  // namespace vk
}  // namespace cryo::conduction
