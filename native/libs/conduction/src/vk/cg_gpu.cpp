// ============================================================================================
// vk/cg_gpu.cpp — chunked GPU preconditioned CG per native/shaders/CG_KERNELS.md (default
// preconditioner: Chebyshev–Jacobi at the frozen kChebDegree/kChebAlpha; CRYO_GPU_PRECOND
// latches "jacobi" as the rollback/A-B reference).
//
// The engine makes ZERO CPU-side decisions inside a chunk (determinism invariant 4): one
// command buffer holding K = 50 full CG iterations is recorded once per solve and resubmitted
// unchanged; the only device→host traffic between chunks is the 8-byte SCAL[rr] readback that
// feeds the chunk-boundary convergence test. α/β/rz/pq live and die on the device.
//
// Sequencing (CG_KERNELS.md "Per-iteration sequencing", incl. the rz-rotation subtlety).
// PRECOND-APPLY is mode-dependent, fixed at recording: Jacobi = the fused cg_precond_dot1;
// Chebyshev = cg_cheb_init → (k−1)×cg_cheb_step → cg_cheb_dot1 (see recordPrecondApply):
//   init : cg_init_residual → PRECOND-APPLY → cg_dot2(mode 1, dstA=0 rz, dstB=5 rr)
//          → cg_scalar(mode 2: SCAL[1] ← SCAL[0], so the first mode-1 β sees rz_init)
//          → cg_update_p (β = 0 from the host SCAL upload ⇒ p = z) → rr copy-out.
//   iter : cg_stencil → cg_dot1_pq → cg_dot2(mode 0, dstA=2 pq) → cg_scalar(mode 0: α)
//          → cg_update_xr → PRECOND-APPLY → cg_dot2(mode 1, dstA=0 rz_new, dstB=5 rr)
//          → cg_scalar(mode 1: β = SCAL[0]/SCAL[1], then SCAL[1] ← SCAL[0]) → cg_update_p.
//   final: cg_true_residual → cg_dot2(mode 0, dstA=5) — the honest ‖b−A·x‖² report — then
//          the full-field X readback.
//
// Dispatch shapes are FIXED (1024×256 grid-stride / 1 workgroup cg_dot2 / 1×1 cg_scalar) and
// never derived from n. No atomics anywhere (the kernels enforce this; the engine adds none).
//
// ‖b‖ is computed HOST-side with the exact fixed-256-block + pairwise-tree reduction shape of
// cg_cpu.cpp, so the chunk-boundary exit formula sqrt(rr)/‖b‖ ≤ tolerance is the CPU engine's
// formula evaluated on the device's rr. See cg_gpu.hpp for the documented chunk quantization.
// ============================================================================================
#include "cg_gpu.hpp"

#include <array>
#include <cmath>
#include <cstdio>   // snprintf (precond describe string)
#include <cstdlib>  // getenv (CRYO_GPU_PRECOND latch)
#include <cstring>
#include <limits>

#include "../cg_cpu.hpp"

namespace cryo::conduction {

GpuFieldHandle::~GpuFieldHandle() {
  if (context && x.buffer != VK_NULL_HANDLE) context->destroyBuffer(x);
}

namespace vk {

namespace {

// SCAL slot map (CG_KERNELS.md): [0]=rz [1]=rzOld [2]=pq [3]=alpha [4]=beta [5]=rr [6]=G
// [7]=spare, [8]=cInit, [7+2j]/[8+2j]=c0_j/c1_j (Chebyshev stencil step j = 1..k−1).
constexpr uint32_t kSlotRz = 0;
constexpr uint32_t kSlotPq = 2;
constexpr uint32_t kSlotRr = 5;
constexpr VkDeviceSize kScalBytes = 16 * sizeof(double);  // [0..7] CG scalars, [8..15] Chebyshev
// cg_cheb_step's top coefficient index is 8 + 2·(k−1); it must fit the 16-double SCAL for
// every degree the CRYO_GPU_PRECOND grammar admits (nothing else bounds it — the shaders read
// unguarded, robustBufferAccess is not enabled).
static_assert(8 + 2 * (kChebMaxDegree - 1) <= 15, "SCAL[16] too small for kChebMaxDegree");
constexpr VkDeviceSize kRrOffset = kSlotRr * sizeof(double);
constexpr VkDeviceSize kPartBytes = 2 * 1024 * sizeof(double);

// ---- Chebyshev–Jacobi preconditioner rationale (constants live in cg_gpu.hpp) ---------------
// λmax = 2 is the EXACT Gershgorin bound on D⁻¹A (diag ≥ G·deg, all off-diagonals −G) for the
// assembled operator with all Robin h ≥ 0 (no caller emits h < 0): estimation-free, never
// tuned. λmin = λmax/α only tunes efficiency, not correctness — the Chebyshev polynomial is
// positive on all of (0, λmax] for every admitted degree, and on all of (0, ∞) for ODD
// degrees (the shipped k = 3). Even degrees (dev grammar only) cross zero just above
// λmax + λmin, so they rest entirely on the Gershgorin bound holding — see CG_KERNELS.md.
// Frozen 2026-08-13 from the tuning sweep (k ∈ {2,3,4} × α ∈ {8,15,20,30,50} on the coupled
// solve-for benchmarks): k=3/α=30 won at 0.5 mm (25.76 s → 21.06 s wall, CG lane ~1.4×) with
// no 1 mm regression (4.97 s → 4.60 s); k=4/α=20 was within 1%. Sweep table in the PR.

// Fill SCAL[8..15] with the k-step Chebyshev recurrence coefficients over [λmax/α, λmax]:
// [8] = cInit = 1/θ; per stencil step j = 1..k−1: [7+2j] = c0_j = ρ_j·ρ_{j−1},
// [8+2j] = c1_j = 2ρ_j/δ (the shader's SCAL[7+2·dstA]/[8+2·dstA]). Pure f64 function of
// (degree, α) — identical bits every run, no data dependence.
void fillChebCoefficients(double* scal, int degree, double alpha) {
  const double lmax = kChebLambdaMax;
  const double lmin = lmax / alpha;
  const double theta = (lmax + lmin) / 2.0;
  const double delta = (lmax - lmin) / 2.0;
  const double sigma1 = theta / delta;
  scal[8] = 1.0 / theta;
  double rhoPrev = delta / theta;
  for (int j = 1; j <= degree - 1; j++) {
    const double rho = 1.0 / (2.0 * sigma1 - rhoPrev);
    scal[7 + 2 * j] = rho * rhoPrev;
    scal[8 + 2 * j] = 2.0 * rho / delta;
    rhoPrev = rho;
  }
}

// ‖a·b‖ with the CPU engine's fixed reduction shape (cg_cpu.cpp): exactly 256 contiguous
// blocks of ceil(n/256), each summed sequentially in ascending index order, combined by the
// fixed pairwise binary tree. Sequential evaluation — same bits as any CPU thread count.
double dotFixedBlocks(const double* a, const double* b, int64_t n) {
  constexpr int64_t kBlocks = 256;
  std::array<double, kBlocks> part{};
  const int64_t chunk = (n + kBlocks - 1) / kBlocks;
  for (int64_t blk = 0; blk < kBlocks; ++blk) {
    int64_t begin = blk * chunk;
    int64_t end = begin + chunk;
    if (begin > n) begin = n;
    if (end > n) end = n;
    double s = 0.0;
    for (int64_t i = begin; i < end; ++i) s += a[i] * b[i];
    part[static_cast<size_t>(blk)] = s;
  }
  int64_t width = kBlocks;
  while (width > 1) {
    const int64_t half = width / 2;
    for (int64_t i = 0; i < half; i++)
      part[static_cast<size_t>(i)] += part[static_cast<size_t>(i + half)];
    width = half;
  }
  return part[0];
}

// The probe's proven full memory barrier (compute|transfer → compute|transfer, union masks).
void fullBarrier(const CgContext& ctx, VkCommandBuffer cb) {
  VkMemoryBarrier mb{};
  mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                     VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  ctx.fn().vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1,
                       &mb, 0, nullptr, 0, nullptr);
}

// Bind + push + dispatch one kernel (descriptor set is bound once per command buffer).
void dispatchKernel(VkCommandBuffer cb, const CgContext& ctx, CgKernel k, const CgPush& pc,
                    uint32_t groups) {
  ctx.fn().vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipeline(k));
  ctx.fn().vkCmdPushConstants(cb, ctx.pipelineLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0,
                              sizeof(CgPush), &pc);
  ctx.fn().vkCmdDispatch(cb, groups, 1, 1);
}

}  // namespace

std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir) {
  std::shared_ptr<CgContext> ctx = CgContext::create(reason, spvDir);
  if (!ctx) return nullptr;

  std::unique_ptr<GpuBackend> backend(new GpuBackend(std::move(ctx)));

  // Preconditioner latch — read the env EXACTLY ONCE, here, before any recording exists.
  // "jacobi": rollback/A-B reference. "cheb": compiled defaults. "cheb:k=K,alpha=A": dev
  // grammar for the tuning sweep (K in [2, kChebMaxDegree], A in [4,64]). getenv is
  // determinism-clean (CRYO_CG_VALIDATE precedent): the iterate sequence is a pure function
  // of inputs + this construction-time latch, which the cross-process determinism gate
  // inherits via the environment.
  bool useCheb = true;  // compiled default: Chebyshev at the frozen (k, α); env overrides
  int degree = kChebDegree;
  double alpha = kChebAlpha;
  std::string rejectedEnv;
  if (const char* env = std::getenv("CRYO_GPU_PRECOND")) {
    const std::string mode(env);
    int k = 0;
    double a = 0.0;
    if (mode.empty() || mode == "jacobi" || mode == "cheb") {
      useCheb = (mode != "jacobi");  // empty = unset = compiled default
    } else if (std::sscanf(env, "cheb:k=%d,alpha=%lf", &k, &a) == 2 && k >= 2 &&
               k <= kChebMaxDegree && a >= 4.0 && a <= 64.0) {
      useCheb = true;
      degree = k;
      alpha = a;
    } else {
      // A rejected value must be LOUD: since the compiled default flipped to Chebyshev, a
      // silently-dropped rollback attempt (CRYO_GPU_PRECOND=JACOBI, a trailing space from a
      // .bat wrapper, an out-of-range sweep point) would run the very preconditioner the
      // operator is trying to switch away from. describe() carries the same disclosure.
      std::fprintf(stderr,
                   "[cryo-gpu] ignoring unrecognized CRYO_GPU_PRECOND='%s' (accepted: jacobi |"
                   " cheb | cheb:k=2..%d,alpha=4..64) — using the compiled default\n",
                   env, kChebMaxDegree);
      rejectedEnv = mode;
    }
  }
  backend->useCheb_ = useCheb;
  backend->chebDegree_ = degree;
  backend->chebAlpha_ = alpha;
  if (useCheb) {
    char desc[48];
    std::snprintf(desc, sizeof(desc), "cheb k=%d a=%g", degree, alpha);
    backend->precondDesc_ = desc;
  } else {
    backend->precondDesc_ = "jacobi";
  }
  if (!rejectedEnv.empty())
    backend->precondDesc_ += " (ignored CRYO_GPU_PRECOND='" + rejectedEnv + "')";

  // One descriptor set for the context's lifetime; its kNumBindings writes are refreshed at
  // each arena build.
  VkDescriptorSetAllocateInfo ai{};
  ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  ai.descriptorPool = backend->ctx_->descriptorPool();
  ai.descriptorSetCount = 1;
  VkDescriptorSetLayout layout = backend->ctx_->descriptorSetLayout();
  ai.pSetLayouts = &layout;
  if (backend->ctx_->fn().vkAllocateDescriptorSets(backend->ctx_->device(), &ai,
                                                     &backend->descriptorSet_) != VK_SUCCESS) {
    reason = "vkAllocateDescriptorSets failed";
    return nullptr;
  }
  return backend;
}

GpuBackend::GpuBackend(std::shared_ptr<CgContext> ctx) : ctx_(std::move(ctx)) {}

GpuBackend::~GpuBackend() { destroyArena(); }

ConductionSolution GpuBackend::solve(const ConductionProblem& problem, int threadCount) {
  fallbackReason_.clear();  // describe()/fallbackReason() reflect the LAST solve only
  AssembledSystem A = asmCache_.assemble(problem);
  if (A.earlyOut) return A.solution;

  ConductionSolution sol;
  std::string reason;
  if (solveOnDevice(A, problem, sol, reason)) return sol;

  // Internal device failure (allocation, submit, ...): degrade THIS solve to the CPU engine
  // and record why — never crash, never return garbage. The arena is torn down so the next
  // GPU attempt starts from a clean slate (pre-arena per-solve semantics).
  fallbackReason_ = "gpu solve fell back to cpu: " + reason;
  lastField_ = nullptr;
  destroyArena();
  return solveAssembled(A, problem, threadCount);
}

bool GpuBackend::solveOnDevice(const AssembledSystem& A, const ConductionProblem& problem,
                               ConductionSolution& sol, std::string& reason) {
  const int64_t n = A.n;
  const int64_t total = static_cast<int64_t>(A.active->size());
  const double tolerance = problem.tolerance;
  const int64_t maxIterations = problem.maxIterations;

  stats_ = GpuSolveStats{};
  sol = ConductionSolution{};
  sol.excludedSolidCells = A.excludedSolidCells;
  sol.excludedPower = A.excludedPower;

  // Precondition (assemble() contract): a non-early-out system always carries its topology
  // arrays. Self-check instead of a blind deref — a violation degrades to the CPU engine,
  // whose entry guard mirrors this.
  if (!A.active || !A.nbTable) {
    reason = "assembled system is missing its topology arrays (active/nbTable)";
    return false;
  }
  if (n <= 0 || n > 100000000) {  // uint32 push-constant + 6n int32 table sanity bound
    reason = "active unknown count out of GPU range (n=" + std::to_string(n) + ")";
    return false;
  }
  // Corruption tripwire (crash-20260810-063346, shared with the CPU loop): a scribbled
  // neighbor table must become a clean failure, never an out-of-bounds device read. The CPU
  // fallback re-validates at ITS entry, so a poisoned table is refused on both paths.
  if (const int64_t bad = firstBadNeighborEntry(A.nbTable->data(), n); bad >= 0) {
    reason = "neighbor table corrupted before upload (entry " + std::to_string(bad) + " = " +
             std::to_string((*A.nbTable)[static_cast<size_t>(bad)]) + ", valid domain [-1, " +
             std::to_string(n) + ")) — memory corruption";
    return false;
  }
  const double kNaN = std::numeric_limits<double>::quiet_NaN();

  // finish(): scatter x onto the full grid — the CPU engine's exact semantics.
  auto finish = [&](const double* x, bool ok, int64_t iterations, double residual,
                    std::string error) {
    sol.T.assign(static_cast<size_t>(total), kNaN);
    const std::vector<int32_t>& active = *A.active;
    for (int64_t idx = 0; idx < total; idx++) {
      const int32_t m = active[static_cast<size_t>(idx)];
      if (m >= 0) sol.T[static_cast<size_t>(idx)] = x[m];
    }
    sol.ok = ok;
    sol.iterations = iterations;
    sol.residual = residual;
    sol.error = std::move(error);
  };

  // ---- ‖b‖ host-side, CPU reduction shape (see header note) ---------------------------------
  const double bNorm = std::sqrt(dotFixedBlocks(A.b.data(), A.b.data(), n));
  if (bNorm == 0.0) {
    // b = 0 → x = 0 exactly (CPU engine parity). No device work; no device-resident field.
    std::vector<double> zeros(static_cast<size_t>(n), 0.0);
    finish(zeros.data(), true, 0, 0.0, std::string());
    lastField_ = nullptr;
    return true;
  }

  // ---- persistent device arena (buffers + descriptors + recorded command buffers) -------------
  // Rebuilt only when the assembly topology (or n) moves; a coupled ladder's ~100 same-topology
  // solves reuse everything and re-upload only x0/diag/b/SCAL below.
  if (!ensureArena(A, reason)) return false;
  const DeviceArena& ar = arena_;
  const CgContext& ctx = *ctx_;
  const VkDeviceSize vecBytes = static_cast<VkDeviceSize>(n) * sizeof(double);
  const VkDeviceSize nbBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(int32_t);

  // ---- per-solve staging writes (the NB region was filled at arena build; it never changes) --
  {
    char* base = static_cast<char*>(ar.upStaging.mapped);
    std::memcpy(base + 0 * vecBytes, A.x0.data(), vecBytes);
    std::memcpy(base + 1 * vecBytes, A.diag.data(), vecBytes);
    std::memcpy(base + 2 * vecBytes, A.b.data(), vecBytes);
    // SCAL = {0,…,0, G, 0} (the CG scalars, host init) + the Chebyshev coefficients [8..15]
    // for the LATCHED (degree, α) — unread when the latched mode is jacobi.
    double scalInit[16] = {0, 0, 0, 0, 0, 0, A.G, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    fillChebCoefficients(scalInit, chebDegree_, chebAlpha_);
    std::memcpy(base + 3 * vecBytes + nbBytes, scalInit, kScalBytes);
    // No-op on HOST_COHERENT types; required on non-coherent ones (VMA host-access flags
    // guarantee HOST_VISIBLE only).
    vmaFlushAllocation(ctx.allocator(), ar.upStaging.allocation, 0, VK_WHOLE_SIZE);
  }

  // Publish the device-resident field handle (N4.4 seam): X persists in the arena, so the
  // handle receives its OWN buffer via a device-to-device copy — its lifetime contract (the
  // most recent successful solve's field) survives arena reuse and teardown. A failure here
  // only forfeits the handle, never the solution.
  auto publishField = [&]() {
    lastField_ = nullptr;
    GpuBuffer dst{};
    std::string copyReason;
    if (!ctx.createDeviceBuffer(vecBytes, dst, copyReason)) {
      stats_.fieldPublishError = "field-handle buffer allocation failed: " + copyReason;
      return;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (ctx.fn().vkBeginCommandBuffer(ar.copyCb, &begin) != VK_SUCCESS) {
      stats_.fieldPublishError = "field-handle copy: vkBeginCommandBuffer failed";
      GpuBuffer tmp = dst;
      ctx.destroyBuffer(tmp);
      return;
    }
    VkBufferCopy c{0, 0, vecBytes};
    ctx.fn().vkCmdCopyBuffer(ar.copyCb, ar.X.buffer, dst.buffer, 1, &c);
    ctx.fn().vkEndCommandBuffer(ar.copyCb);
    if (const VkResult cvr = ctx.submitAndWait(ar.copyCb); cvr != VK_SUCCESS) {
      stats_.fieldPublishError =
          "field-handle copy submit failed (VkResult " + std::to_string(static_cast<int>(cvr)) +
          ")";
      GpuBuffer tmp = dst;
      ctx.destroyBuffer(tmp);
      return;
    }
    auto field = std::make_shared<GpuFieldHandle>();
    field->context = ctx_;
    field->x = dst;
    field->n = n;
    field->active = A.active;
    lastField_ = std::move(field);
  };

  // ---- run: init → rr(0) --------------------------------------------------------------------
  const bool useTimestamps = ctx.timestampsValid();
  VkResult vr = ctx.submitAndWait(arenaFreshlyBuilt_ ? ar.initFullCb : ar.initWarmCb);
  arenaFreshlyBuilt_ = false;
  if (vr != VK_SUCCESS) {
    reason = "init submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  auto readRr = [&]() {
    vmaInvalidateAllocation(ctx.allocator(), ar.rrStaging.allocation, 0, VK_WHOLE_SIZE);
    double rr = 0.0;
    std::memcpy(&rr, ar.rrStaging.mapped, sizeof(double));
    return rr;
  };
  double relRes = std::sqrt(readRr()) / bNorm;
  sol.residualHistory.push_back(relRes);
  if (relRes <= tolerance) {
    // Converged at the initial guess (CPU parity: finish(true, 0, relRes)). X still holds x0.
    finish(A.x0.data(), true, 0, relRes, std::string());
    publishField();
    return true;
  }

  // ---- run: chunks of K iterations, convergence test ONLY at chunk boundaries ----------------
  int64_t it = 0;
  bool converged = false;
  bool nonFinite = false;
  while (it < maxIterations) {
    vr = ctx.submitAndWait(ar.chunkCb);
    if (vr != VK_SUCCESS) {
      reason = "chunk submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
      return false;
    }
    it += kChunkIterations;
    stats_.chunks++;
    if (useTimestamps) {
      uint64_t ts[2] = {0, 0};
        if (ctx_->fn().vkGetQueryPoolResults(ctx_->device(), ctx_->queryPool(), 0, 2, sizeof(ts), ts,
                                sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS) {
        stats_.chunkMs.push_back(static_cast<double>(ts[1] - ts[0]) *
                                 static_cast<double>(ctx.timestampPeriodNs()) * 1e-6);
      }
    }
    relRes = std::sqrt(readRr()) / bNorm;
    sol.residualHistory.push_back(relRes);
    if (!std::isfinite(relRes)) {  // SPD breakdown guard tripped into non-finite territory
      nonFinite = true;
      break;
    }
    if (relRes <= tolerance) {
      converged = true;
      break;
    }
  }
  stats_.iterations = it;

  // ---- run: final (honest residual + X readback) ----------------------------------------------
  vr = ctx.submitAndWait(ar.finalCb);
  if (vr != VK_SUCCESS) {
    reason = "final submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  const double trueRelRes = std::sqrt(readRr()) / bNorm;
  vmaInvalidateAllocation(ctx.allocator(), ar.xStaging.allocation, 0, VK_WHOLE_SIZE);
  const double* x = static_cast<const double*>(ar.xStaging.mapped);

  std::string error;
  if (nonFinite) {
    error = "GPU CG produced a non-finite residual at iteration " + std::to_string(it) +
            " (chunk boundary) — breakdown";
  } else if (!converged) {
    error = "CG did not converge in " + std::to_string(it) +
            " iterations (chunk-quantized; maxIterations " + std::to_string(maxIterations) +
            ", relative residual " + std::to_string(relRes) + ", target " +
            std::to_string(tolerance) + ")";
  }
  finish(x, converged, it, trueRelRes, std::move(error));

  // ---- device-resident field handle (N4.4 publish path) --------------------------------------
  publishField();
  return true;
}

bool GpuBackend::ensureArena(const AssembledSystem& A, std::string& reason) {
  if (arena_.valid && arena_.topoTag == A.nbTable && arena_.n == A.n) return true;
  destroyArena();

  DeviceArena& ar = arena_;
  const CgContext& ctx = *ctx_;
  const int64_t n = A.n;
  const uint32_t n32 = static_cast<uint32_t>(n);
  const VkDeviceSize vecBytes = static_cast<VkDeviceSize>(n) * sizeof(double);
  const VkDeviceSize nbBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(int32_t);
  const VkDeviceSize upBytes = 3 * vecBytes + nbBytes + kScalBytes;

  // ---- device + staging buffers ---------------------------------------------------------------
  if (!ctx.createDeviceBuffer(vecBytes, ar.X, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.R, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.Z, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.P, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.Q, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.DIAG, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.B, reason) ||
      !ctx.createDeviceBuffer(nbBytes, ar.NB, reason) ||
      !ctx.createDeviceBuffer(kPartBytes, ar.PART, reason) ||
      !ctx.createDeviceBuffer(kScalBytes, ar.SCAL, reason) ||
      !ctx.createDeviceBuffer(vecBytes, ar.CHEB, reason) ||
      !ctx.createHostBuffer(upBytes, /*forReadback=*/false, ar.upStaging, reason) ||
      !ctx.createHostBuffer(sizeof(double), /*forReadback=*/true, ar.rrStaging, reason) ||
      !ctx.createHostBuffer(vecBytes, /*forReadback=*/true, ar.xStaging, reason)) {
    destroyArena();
    return false;
  }

  // ---- one descriptor set, written once per arena (bindings 0..kNumBindings−1 per the
  // contract table) ----
  // The set's contents are read at SUBMIT time, so the pre-recorded command buffers below stay
  // valid for every solve of this arena (all referenced buffers persist with it).
  {
    const VkBuffer bufs[kNumBindings] = {ar.X.buffer,    ar.R.buffer,    ar.Z.buffer,
                                         ar.P.buffer,    ar.Q.buffer,    ar.DIAG.buffer,
                                         ar.B.buffer,    ar.NB.buffer,   ar.PART.buffer,
                                         ar.SCAL.buffer, ar.CHEB.buffer};
    VkDescriptorBufferInfo infos[kNumBindings];
    VkWriteDescriptorSet writes[kNumBindings];
    for (uint32_t i = 0; i < kNumBindings; i++) {
      infos[i] = {bufs[i], 0, VK_WHOLE_SIZE};
      writes[i] = VkWriteDescriptorSet{};
      writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes[i].dstSet = descriptorSet_;
      writes[i].dstBinding = i;
      writes[i].descriptorCount = 1;
      writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      writes[i].pBufferInfo = &infos[i];
    }
    ctx.fn().vkUpdateDescriptorSets(ctx.device(), kNumBindings, writes, 0, nullptr);
  }

  // ---- the NB staging region — filled ONCE; per-solve staging writes never touch it ----------
  {
    char* base = static_cast<char*>(ar.upStaging.mapped);
    std::memcpy(base + 3 * vecBytes, A.nbTable->data(), nbBytes);
    vmaFlushAllocation(ctx.allocator(), ar.upStaging.allocation, 0, VK_WHOLE_SIZE);
  }

  // ---- command buffers (all resubmittable — recorded once per arena) -------------------------
  ar.initFullCb = ctx.allocCommandBuffer();
  ar.initWarmCb = ctx.allocCommandBuffer();
  ar.chunkCb = ctx.allocCommandBuffer();
  ar.finalCb = ctx.allocCommandBuffer();
  ar.copyCb = ctx.allocCommandBuffer();
  if (ar.initFullCb == VK_NULL_HANDLE || ar.initWarmCb == VK_NULL_HANDLE ||
      ar.chunkCb == VK_NULL_HANDLE || ar.finalCb == VK_NULL_HANDLE ||
      ar.copyCb == VK_NULL_HANDLE) {
    reason = "command buffer allocation failed";
    destroyArena();
    return false;
  }

  VkCommandBufferBeginInfo beginMulti{};  // flags 0: resubmitted between fences
  beginMulti.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

  const bool useTimestamps = ctx.timestampsValid();

  // Record ONE preconditioner application ending with z = M⁻¹r in Z and {r·z, r·r} partials
  // in PART — the latched mode decides which. Jacobi: the fused PrecondDot1. Chebyshev:
  // ChebInit + (k−1)×ChebStep ping-ponging Z↔CHEB (parity arranged so z_k lands in Z),
  // then ChebDot1 for the partials. fullBarrier between every dispatch, as everywhere.
  auto recordPrecondApply = [&](VkCommandBuffer cb) {
    const CgPush pcN{n32, 0, 0, 0};
    if (!useCheb_) {
      dispatchKernel(cb, ctx, CgKernel::PrecondDot1, pcN, kNGroups);
      fullBarrier(ctx, cb);
      return;
    }
    const int steps = chebDegree_ - 1;               // stencil steps j = 1..k−1
    const bool initToZ = (steps % 2) == 0;           // z_k must land in Z
    dispatchKernel(cb, ctx, CgKernel::ChebInit, CgPush{n32, initToZ ? 0u : 1u, 0, 0},
                   kNGroups);
    fullBarrier(ctx, cb);
    bool srcIsZ = initToZ;
    for (int j = 1; j <= steps; j++) {
      // mode bit0: 0 = gather Z → write CHEB, 1 = gather CHEB → write Z; bit1: first step
      // (z_{j−1} = 0). dstA = j selects the coefficient pair SCAL[7+2j]/[8+2j].
      const uint32_t mode = (srcIsZ ? 0u : 1u) | (j == 1 ? 2u : 0u);
      dispatchKernel(cb, ctx, CgKernel::ChebStep,
                     CgPush{n32, mode, static_cast<uint32_t>(j), 0}, kNGroups);
      fullBarrier(ctx, cb);
      srcIsZ = !srcIsZ;
    }
    dispatchKernel(cb, ctx, CgKernel::ChebDot1, pcN, kNGroups);
    fullBarrier(ctx, cb);
  };

  // ---- record: init (upload + zero-fill + the CG_KERNELS.md init sequence + rr copy-out) ----
  // Two variants: FULL uploads the neighbor table too (first solve of a topology); WARM skips
  // that 6n·int32 copy — the only difference. Everything else is identical, including the
  // zero-fills (p = z + 0·p must not read garbage — 0·NaN would poison p).
  for (int variant = 0; variant < 2; variant++) {
    VkCommandBuffer initCb = variant == 0 ? ar.initFullCb : ar.initWarmCb;
    ctx.fn().vkBeginCommandBuffer(initCb, &beginMulti);
    VkBufferCopy c{};
    c.srcOffset = 0 * vecBytes; c.dstOffset = 0; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.X.buffer, 1, &c);
    c.srcOffset = 1 * vecBytes; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.DIAG.buffer, 1, &c);
    c.srcOffset = 2 * vecBytes; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.B.buffer, 1, &c);
    if (variant == 0) {
      c.srcOffset = 3 * vecBytes; c.size = nbBytes;
      ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.NB.buffer, 1, &c);
    }
    c.srcOffset = 3 * vecBytes + nbBytes; c.size = kScalBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, ar.upStaging.buffer, ar.SCAL.buffer, 1, &c);
    ctx.fn().vkCmdFillBuffer(initCb, ar.R.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.Z.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.P.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.Q.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.PART.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, ar.CHEB.buffer, 0, VK_WHOLE_SIZE, 0);
    fullBarrier(ctx, initCb);

    ctx.fn().vkCmdBindDescriptorSets(initCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(),
                                     0, 1, &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    dispatchKernel(initCb, ctx, CgKernel::InitResidual, pcN, kNGroups);  // r = b − A·x0
    fullBarrier(ctx, initCb);
    recordPrecondApply(initCb);  // z = M⁻¹r + {r·z, r·r} partials (latched mode)
    dispatchKernel(initCb, ctx, CgKernel::Dot2, CgPush{n32, 1, kSlotRz, kSlotRr}, 1);
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::Scalar, CgPush{n32, 2, 0, 0}, 1);  // SCAL[1] ← SCAL[0]
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::UpdateP, pcN, kNGroups);       // p = z (β = 0)
    fullBarrier(ctx, initCb);
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(initCb, ar.SCAL.buffer, ar.rrStaging.buffer, 1, &rrCopy);
    ctx.fn().vkEndCommandBuffer(initCb);
  }

  // ---- record: one chunk = K fixed iterations + the 8-byte rr copy-out ----------------------
  {
    ctx.fn().vkBeginCommandBuffer(ar.chunkCb, &beginMulti);
    if (useTimestamps) {
        ctx.fn().vkCmdResetQueryPool(ar.chunkCb, ctx.queryPool(), 0, 2);
      ctx.fn().vkCmdWriteTimestamp(ar.chunkCb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, ctx.queryPool(), 0);
    }
    ctx.fn().vkCmdBindDescriptorSets(ar.chunkCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(),
                                     0, 1, &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    for (int64_t k = 0; k < kChunkIterations; k++) {
      dispatchKernel(ar.chunkCb, ctx, CgKernel::Stencil, pcN, kNGroups);    // q = A·p
      fullBarrier(ctx, ar.chunkCb);
      dispatchKernel(ar.chunkCb, ctx, CgKernel::Dot1Pq, pcN, kNGroups);     // p·q partials
      fullBarrier(ctx, ar.chunkCb);
      dispatchKernel(ar.chunkCb, ctx, CgKernel::Dot2, CgPush{n32, 0, kSlotPq, 0}, 1);
      fullBarrier(ctx, ar.chunkCb);
      dispatchKernel(ar.chunkCb, ctx, CgKernel::Scalar, CgPush{n32, 0, 0, 0}, 1);  // α = rz/pq
      fullBarrier(ctx, ar.chunkCb);
      dispatchKernel(ar.chunkCb, ctx, CgKernel::UpdateXr, pcN, kNGroups);   // x += αp; r −= αq
      fullBarrier(ctx, ar.chunkCb);
      recordPrecondApply(ar.chunkCb);  // z = M⁻¹r + {r·z, r·r} partials (latched mode)
      // NEW rz into SCAL[0], rr into SCAL[5]; cg_scalar mode 1 must run IMMEDIATELY after —
      // it divides SCAL[0]/SCAL[1] then rotates SCAL[1] ← SCAL[0] (the contract's ordering
      // subtlety).
      dispatchKernel(ar.chunkCb, ctx, CgKernel::Dot2, CgPush{n32, 1, kSlotRz, kSlotRr}, 1);
      fullBarrier(ctx, ar.chunkCb);
      dispatchKernel(ar.chunkCb, ctx, CgKernel::Scalar, CgPush{n32, 1, 0, 0}, 1);  // β + rotate
      fullBarrier(ctx, ar.chunkCb);
      dispatchKernel(ar.chunkCb, ctx, CgKernel::UpdateP, pcN, kNGroups);    // p = z + βp
      fullBarrier(ctx, ar.chunkCb);
    }
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(ar.chunkCb, ar.SCAL.buffer, ar.rrStaging.buffer, 1, &rrCopy);
    if (useTimestamps)
      ctx.fn().vkCmdWriteTimestamp(ar.chunkCb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ctx.queryPool(), 1);
    ctx.fn().vkEndCommandBuffer(ar.chunkCb);
  }

  // ---- record: final (honest true residual + full-field X readback) --------------------------
  {
    ctx.fn().vkBeginCommandBuffer(ar.finalCb, &beginMulti);
    ctx.fn().vkCmdBindDescriptorSets(ar.finalCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(),
                                     0, 1, &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    dispatchKernel(ar.finalCb, ctx, CgKernel::TrueResidual, pcN, kNGroups);  // (b − A·x)² partials
    fullBarrier(ctx, ar.finalCb);
    dispatchKernel(ar.finalCb, ctx, CgKernel::Dot2, CgPush{n32, 0, kSlotRr, 0}, 1);
    fullBarrier(ctx, ar.finalCb);
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(ar.finalCb, ar.SCAL.buffer, ar.rrStaging.buffer, 1, &rrCopy);
    VkBufferCopy xCopy{0, 0, vecBytes};
    ctx.fn().vkCmdCopyBuffer(ar.finalCb, ar.X.buffer, ar.xStaging.buffer, 1, &xCopy);
    ctx.fn().vkEndCommandBuffer(ar.finalCb);
  }

  ar.n = n;
  ar.topoTag = A.nbTable;
  ar.valid = true;
  arenaFreshlyBuilt_ = true;
  return true;
}

void GpuBackend::destroyArena() {
  const CgContext& ctx = *ctx_;
  ctx.fn().vkQueueWaitIdle(ctx.queue());
  GpuBuffer* bufs[] = {&arena_.X,    &arena_.R,    &arena_.Z,    &arena_.P,
                       &arena_.Q,    &arena_.DIAG, &arena_.B,    &arena_.NB,
                       &arena_.PART, &arena_.SCAL, &arena_.CHEB, &arena_.upStaging,
                       &arena_.rrStaging, &arena_.xStaging};
  for (GpuBuffer* b : bufs)
    if (b->buffer != VK_NULL_HANDLE) ctx.destroyBuffer(*b);
  VkCommandBuffer all[] = {arena_.initFullCb, arena_.initWarmCb, arena_.chunkCb, arena_.finalCb,
                           arena_.copyCb};
  VkCommandBuffer toFree[5];
  uint32_t count = 0;
  for (VkCommandBuffer cb : all)
    if (cb != VK_NULL_HANDLE) toFree[count++] = cb;
  if (count > 0)
    ctx.fn().vkFreeCommandBuffers(ctx.device(), ctx.commandPool(), count, toFree);
  arena_ = DeviceArena{};
  arenaFreshlyBuilt_ = false;
}

}  // namespace vk
}  // namespace cryo::conduction
