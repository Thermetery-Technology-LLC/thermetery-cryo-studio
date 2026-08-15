// ============================================================================================
// vk/cg_gpu.hpp — the N1.3 chunked GPU PCG engine (D-N6) behind the ConductionBackend surface.
//
// Implements CG_KERNELS.md exactly: one kNumBindings-binding descriptor set written once per
// arena, host SCAL init (CG scalars + the Chebyshev coefficients), the documented init
// sequence (cg_scalar mode 2 rotate), a PRE-RECORDED K = 50-iteration command buffer
// resubmitted between 8-byte SCAL[rr] readbacks, fixed dispatch shapes (1024×256
// elementwise/partials, 1 workgroup cg_dot2, 1×1 cg_scalar), and the final cg_true_residual
// honest-report pass. The preconditioner (default Chebyshev–Jacobi k=3/α=30; CRYO_GPU_PRECOND
// overrides) is LATCHED at construction, so the iterate sequence stays a pure function of
// (problem inputs, construction-time env) — see CG_KERNELS.md's Chebyshev section.
//
// Convergence semantics vs the CPU engine (cg_cpu.cpp) — DOCUMENTED QUANTIZATION:
//   * The exit formula is the CPU's: relRes = sqrt(r·r)/‖b‖ ≤ tolerance, with ‖b‖ computed
//     host-side by the SAME fixed-256-block + binary-tree reduction shape the CPU uses.
//   * The test runs ONLY at chunk boundaries (every 50 iterations — determinism invariant 3),
//     so the GPU iteration count quantizes UP to the next multiple of 50 past the point the
//     CPU engine would have stopped. The SOLUTION gate is toleranced (|ΔT|∞, Rjc); the
//     iteration count is report-only for the GPU path.
//   * sol.residual is the HONEST true residual ‖b−A·x‖/‖b‖ from cg_true_residual (contract
//     "final" step), not the recursive CG residual the CPU engine reports. Both satisfy the
//     tolerance at convergence.
//   * residualHistory holds CHUNK-BOUNDARY values only (init + one entry per chunk), by
//     construction — per-iteration residuals never leave the device.
// ============================================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../assemble.hpp"
#include "context.hpp"
#include "cryo/conduction.hpp"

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

// Chunk protocol constant (CG_KERNELS.md / D-N6): iterations per pre-recorded command buffer.
inline constexpr int64_t kChunkIterations = 50;

// Compiled Chebyshev–Jacobi defaults, frozen 2026-08-13 from the k×α tuning sweep (rationale
// + sweep summary above fillChebCoefficients in cg_gpu.cpp). kChebMaxDegree bounds the
// CRYO_GPU_PRECOND dev grammar and is statically tied to the 16-double SCAL layout
// (static_assert next to kScalBytes in cg_gpu.cpp) — raise BOTH or neither.
inline constexpr int kChebDegree = 3;
inline constexpr double kChebLambdaMax = 2.0;
inline constexpr double kChebAlpha = 30.0;
inline constexpr int kChebMaxDegree = 4;

/// Perf/diagnostic surface for the gpu ctests. GPU times come from the 2-slot timestamp query
/// pool written at chunk start/end (absent on queues without timestamp support — chunkMs then
/// stays empty; the math is identical either way).
struct GpuSolveStats {
  int64_t chunks{0};             ///< 50-iteration chunks submitted (excludes init/final passes).
  int64_t iterations{0};         ///< chunk-quantized iteration count (== chunks·50).
  std::vector<double> chunkMs;   ///< GPU milliseconds per chunk, submission order.
  /// Non-empty ⇔ the SOLVE succeeded but the device-to-device copy publishing lastField()
  /// failed (allocation/begin/submit — e.g. VRAM pressure from a coexisting windowed device),
  /// so lastField() is nullptr for this solve. The solution itself is unaffected. Before the
  /// arena rework the publish was a non-fallible ownership transfer; the copy made it fallible,
  /// and this field keeps that failure observable instead of silent.
  std::string fieldPublishError;
};

/// The concrete GPU backend. Create via makeGpuBackend(); use through ConductionBackend or
/// directly (the gpu ctests need lastStats()).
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
  /// names the latched preconditioner mode (audit trail for the CRYO_GPU_PRECOND latch).
  std::string describe() const override {
    const std::string base = fallbackReason_.empty()
               ? "gpu — " + ctx_->deviceName()
               : "cpu (degraded from gpu — " + ctx_->deviceName() + "): " + fallbackReason_;
    return base + " [precond=" + precondDesc_ + "]";
  }
  const std::string& fallbackReason() const override { return fallbackReason_; }
  std::shared_ptr<GpuFieldHandle> lastField() const override { return lastField_; }

  const GpuSolveStats& lastStats() const { return stats_; }
  const CgContext& context() const { return *ctx_; }

 private:
  friend std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir);
  explicit GpuBackend(std::shared_ptr<CgContext> ctx);

  // Device-side PCG per CG_KERNELS.md. false = device-level failure (reason set) → caller
  // falls back to the CPU engine for this solve (after destroyArena()). Never throws.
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
    VkCommandBuffer initFullCb{VK_NULL_HANDLE};  ///< upload incl. NB — first solve of a topology.
    VkCommandBuffer initWarmCb{VK_NULL_HANDLE};  ///< upload excl. NB — subsequent solves.
    VkCommandBuffer chunkCb{VK_NULL_HANDLE};
    VkCommandBuffer finalCb{VK_NULL_HANDLE};
    VkCommandBuffer copyCb{VK_NULL_HANDLE};      ///< re-recorded per publishField.
    bool valid{false};
  };
  bool ensureArena(const AssembledSystem& A, std::string& reason);  ///< build iff tag/n moved.
  void destroyArena();

  std::shared_ptr<CgContext> ctx_;
  VkDescriptorSet descriptorSet_{VK_NULL_HANDLE};  // allocated once; rewritten per arena build.
  std::string fallbackReason_;
  std::shared_ptr<GpuFieldHandle> lastField_;
  AssemblyCache asmCache_;  ///< topology reuse across this backend's solves (byte-neutral).
  DeviceArena arena_;
  bool arenaFreshlyBuilt_{false};  ///< this solve must use initFullCb (NB not yet uploaded).

  /// Preconditioner mode, latched ONCE in makeGpuBackend() from CRYO_GPU_PRECOND ("jacobi" |
  /// "cheb" | dev grammar "cheb:k=K,alpha=A") — arena recording reads only these members, so
  /// the iterate sequence stays a pure function of (problem inputs, construction-time env).
  /// In-class values mirror the compiled default (cheb at the frozen constants above), so a
  /// hypothetical construction path that skipped the latch could not silently diverge from
  /// the documented default; makeGpuBackend() always overwrites them anyway.
  bool useCheb_{true};
  int chebDegree_{kChebDegree};
  double chebAlpha_{kChebAlpha};
  /// describe() audit string, set at construction; initializer == the defaults above.
  std::string precondDesc_{"cheb k=3 a=30"};
  GpuSolveStats stats_;
};

/// Try to stand up the GPU backend: OS-loader per-context dispatch (no volk — see context.hpp)
/// → instance → device pick (shaderFloat64 required) → pipelines from the committed SPIR-V.
/// nullptr + reason on ANY failure (never throws, never crashes) — the makeConductionBackend()
/// factory maps that to the CPU fallback.
std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir = {});

}  // namespace vk
}  // namespace cryo::conduction
