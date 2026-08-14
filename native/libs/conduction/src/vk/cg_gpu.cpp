// ============================================================================================
// vk/cg_gpu.cpp — chunked GPU Jacobi-PCG per native/shaders/CG_KERNELS.md.
//
// The engine makes ZERO CPU-side decisions inside a chunk (determinism invariant 4): one
// command buffer holding K = 50 full CG iterations is recorded once per solve and resubmitted
// unchanged; the only device→host traffic between chunks is the 8-byte SCAL[rr] readback that
// feeds the chunk-boundary convergence test. α/β/rz/pq live and die on the device.
//
// Sequencing (CG_KERNELS.md "Per-iteration sequencing", incl. the rz-rotation subtlety):
//   init : cg_init_residual → cg_precond_dot1 → cg_dot2(mode 1, dstA=0 rz, dstB=5 rr)
//          → cg_scalar(mode 2: SCAL[1] ← SCAL[0], so the first mode-1 β sees rz_init)
//          → cg_update_p (β = 0 from the host SCAL upload ⇒ p = z) → rr copy-out.
//   iter : cg_stencil → cg_dot1_pq → cg_dot2(mode 0, dstA=2 pq) → cg_scalar(mode 0: α)
//          → cg_update_xr → cg_precond_dot1 → cg_dot2(mode 1, dstA=0 rz_new, dstB=5 rr)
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
#include <cstring>
#include <limits>

#include "../cg_cpu.hpp"

namespace cryo::conduction {

GpuFieldHandle::~GpuFieldHandle() {
  if (context && x.buffer != VK_NULL_HANDLE) context->destroyBuffer(x);
}

namespace vk {

namespace {

// SCAL slot map (CG_KERNELS.md): [0]=rz [1]=rzOld [2]=pq [3]=alpha [4]=beta [5]=rr [6]=G [7]=spare.
constexpr uint32_t kSlotRz = 0;
constexpr uint32_t kSlotPq = 2;
constexpr uint32_t kSlotRr = 5;
constexpr VkDeviceSize kScalBytes = 8 * sizeof(double);
constexpr VkDeviceSize kRrOffset = kSlotRr * sizeof(double);
constexpr VkDeviceSize kPartBytes = 2 * 1024 * sizeof(double);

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

// RAII cleanup for the per-solve device/staging buffers + command buffers.
struct SolveScope {
  const CgContext* ctx{nullptr};
  std::vector<GpuBuffer*> buffers;
  std::vector<VkCommandBuffer> cbs;
  ~SolveScope() {
    if (!ctx) return;
    ctx->fn().vkQueueWaitIdle(ctx->queue());
    for (GpuBuffer* b : buffers)
      if (b->buffer != VK_NULL_HANDLE) ctx->destroyBuffer(*b);
    if (!cbs.empty())
      ctx->fn().vkFreeCommandBuffers(ctx->device(), ctx->commandPool(),
                                     static_cast<uint32_t>(cbs.size()), cbs.data());
  }
};

}  // namespace

std::unique_ptr<GpuBackend> makeGpuBackend(std::string& reason, const std::string& spvDir) {
  std::shared_ptr<CgContext> ctx = CgContext::create(reason, spvDir);
  if (!ctx) return nullptr;

  std::unique_ptr<GpuBackend> backend(new GpuBackend(std::move(ctx)));

  // One descriptor set for the context's lifetime; its 10 writes are refreshed once per solve.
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

GpuBackend::~GpuBackend() = default;

ConductionSolution GpuBackend::solve(const ConductionProblem& problem, int threadCount) {
  fallbackReason_.clear();  // describe()/fallbackReason() reflect the LAST solve only
  AssembledSystem A = asmCache_.assemble(problem);
  if (A.earlyOut) return A.solution;

  ConductionSolution sol;
  std::string reason;
  if (solveOnDevice(A, problem, sol, reason)) return sol;

  // Internal device failure (allocation, submit, ...): degrade THIS solve to the CPU engine
  // and record why — never crash, never return garbage.
  fallbackReason_ = "gpu solve fell back to cpu: " + reason;
  lastField_ = nullptr;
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
  const uint32_t n32 = static_cast<uint32_t>(n);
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

  // ---- device + staging buffers ---------------------------------------------------------------
  const VkDeviceSize vecBytes = static_cast<VkDeviceSize>(n) * sizeof(double);
  const VkDeviceSize nbBytes = static_cast<VkDeviceSize>(n) * 6 * sizeof(int32_t);
  const VkDeviceSize upBytes = 3 * vecBytes + nbBytes + kScalBytes;

  GpuBuffer X{}, R{}, Z{}, P{}, Q{}, DIAG{}, B{}, NB{}, PART{}, SCAL{};
  GpuBuffer upStaging{}, rrStaging{}, xStaging{};
  SolveScope scope;
  scope.ctx = ctx_.get();
  scope.buffers = {&X, &R, &Z, &P, &Q, &DIAG, &B, &NB, &PART, &SCAL,
                   &upStaging, &rrStaging, &xStaging};

  const CgContext& ctx = *ctx_;
  if (!ctx.createDeviceBuffer(vecBytes, X, reason) ||
      !ctx.createDeviceBuffer(vecBytes, R, reason) ||
      !ctx.createDeviceBuffer(vecBytes, Z, reason) ||
      !ctx.createDeviceBuffer(vecBytes, P, reason) ||
      !ctx.createDeviceBuffer(vecBytes, Q, reason) ||
      !ctx.createDeviceBuffer(vecBytes, DIAG, reason) ||
      !ctx.createDeviceBuffer(vecBytes, B, reason) ||
      !ctx.createDeviceBuffer(nbBytes, NB, reason) ||
      !ctx.createDeviceBuffer(kPartBytes, PART, reason) ||
      !ctx.createDeviceBuffer(kScalBytes, SCAL, reason) ||
      !ctx.createHostBuffer(upBytes, /*forReadback=*/false, upStaging, reason) ||
      !ctx.createHostBuffer(sizeof(double), /*forReadback=*/true, rrStaging, reason) ||
      !ctx.createHostBuffer(vecBytes, /*forReadback=*/true, xStaging, reason)) {
    return false;
  }

  // ---- one descriptor set, written once per solve (bindings 0..9 per the contract table) ----
  {
    const VkBuffer bufs[10] = {X.buffer,    R.buffer, Z.buffer,  P.buffer,    Q.buffer,
                               DIAG.buffer, B.buffer, NB.buffer, PART.buffer, SCAL.buffer};
    VkDescriptorBufferInfo infos[10];
    VkWriteDescriptorSet writes[10];
    for (uint32_t i = 0; i < 10; i++) {
      infos[i] = {bufs[i], 0, VK_WHOLE_SIZE};
      writes[i] = VkWriteDescriptorSet{};
      writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes[i].dstSet = descriptorSet_;
      writes[i].dstBinding = i;
      writes[i].descriptorCount = 1;
      writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      writes[i].pBufferInfo = &infos[i];
    }
    ctx.fn().vkUpdateDescriptorSets(ctx.device(), 10, writes, 0, nullptr);
  }

  // ---- fill the upload staging arena ---------------------------------------------------------
  {
    char* base = static_cast<char*>(upStaging.mapped);
    std::memcpy(base + 0 * vecBytes, A.x0.data(), vecBytes);
    std::memcpy(base + 1 * vecBytes, A.diag.data(), vecBytes);
    std::memcpy(base + 2 * vecBytes, A.b.data(), vecBytes);
    std::memcpy(base + 3 * vecBytes, A.nbTable->data(), nbBytes);
    const double scalInit[8] = {0, 0, 0, 0, 0, 0, A.G, 0};  // SCAL = {0,…,0, G, 0} (host init)
    std::memcpy(base + 3 * vecBytes + nbBytes, scalInit, kScalBytes);
    // No-op on HOST_COHERENT types; required on non-coherent ones (VMA host-access flags
    // guarantee HOST_VISIBLE only).
    vmaFlushAllocation(ctx.allocator(), upStaging.allocation, 0, VK_WHOLE_SIZE);
  }

  // ---- command buffers ------------------------------------------------------------------------
  VkCommandBuffer initCb = ctx.allocCommandBuffer();
  VkCommandBuffer chunkCb = ctx.allocCommandBuffer();
  VkCommandBuffer finalCb = ctx.allocCommandBuffer();
  if (initCb == VK_NULL_HANDLE || chunkCb == VK_NULL_HANDLE || finalCb == VK_NULL_HANDLE) {
    reason = "command buffer allocation failed";
    return false;
  }
  scope.cbs = {initCb, chunkCb, finalCb};

  VkCommandBufferBeginInfo beginOnce{};
  beginOnce.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  beginOnce.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  VkCommandBufferBeginInfo beginMulti{};  // chunk buffer: resubmitted between fences (flags 0)
  beginMulti.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

  const bool useTimestamps = ctx.timestampsValid();

  // ---- record: init (upload + zero-fill + the CG_KERNELS.md init sequence + rr copy-out) ----
  {
    ctx.fn().vkBeginCommandBuffer(initCb, &beginOnce);
    VkBufferCopy c{};
    c.srcOffset = 0 * vecBytes; c.dstOffset = 0; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, upStaging.buffer, X.buffer, 1, &c);
    c.srcOffset = 1 * vecBytes; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, upStaging.buffer, DIAG.buffer, 1, &c);
    c.srcOffset = 2 * vecBytes; c.size = vecBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, upStaging.buffer, B.buffer, 1, &c);
    c.srcOffset = 3 * vecBytes; c.size = nbBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, upStaging.buffer, NB.buffer, 1, &c);
    c.srcOffset = 3 * vecBytes + nbBytes; c.size = kScalBytes;
    ctx.fn().vkCmdCopyBuffer(initCb, upStaging.buffer, SCAL.buffer, 1, &c);
    // Zero-fill the work vectors (p = z + 0·p must not read garbage — 0·NaN would poison p).
    ctx.fn().vkCmdFillBuffer(initCb, R.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, Z.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, P.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, Q.buffer, 0, VK_WHOLE_SIZE, 0);
    ctx.fn().vkCmdFillBuffer(initCb, PART.buffer, 0, VK_WHOLE_SIZE, 0);
    fullBarrier(ctx, initCb);

    ctx.fn().vkCmdBindDescriptorSets(initCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(), 0, 1,
                            &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    dispatchKernel(initCb, ctx, CgKernel::InitResidual, pcN, kNGroups);  // r = b − A·x0
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::PrecondDot1, pcN, kNGroups);   // z, {r·z, r·r} partials
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::Dot2, CgPush{n32, 1, kSlotRz, kSlotRr}, 1);
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::Scalar, CgPush{n32, 2, 0, 0}, 1);  // SCAL[1] ← SCAL[0]
    fullBarrier(ctx, initCb);
    dispatchKernel(initCb, ctx, CgKernel::UpdateP, pcN, kNGroups);       // p = z (β = 0)
    fullBarrier(ctx, initCb);
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(initCb, SCAL.buffer, rrStaging.buffer, 1, &rrCopy);
    ctx.fn().vkEndCommandBuffer(initCb);
  }

  // ---- record: one chunk = K fixed iterations + the 8-byte rr copy-out ----------------------
  {
    ctx.fn().vkBeginCommandBuffer(chunkCb, &beginMulti);
    if (useTimestamps) {
        ctx.fn().vkCmdResetQueryPool(chunkCb, ctx.queryPool(), 0, 2);
      ctx.fn().vkCmdWriteTimestamp(chunkCb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, ctx.queryPool(), 0);
    }
    ctx.fn().vkCmdBindDescriptorSets(chunkCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(), 0, 1,
                            &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    for (int64_t k = 0; k < kChunkIterations; k++) {
      dispatchKernel(chunkCb, ctx, CgKernel::Stencil, pcN, kNGroups);    // q = A·p
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::Dot1Pq, pcN, kNGroups);     // p·q partials
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::Dot2, CgPush{n32, 0, kSlotPq, 0}, 1);
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::Scalar, CgPush{n32, 0, 0, 0}, 1);  // α = rz/pq
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::UpdateXr, pcN, kNGroups);   // x += αp; r −= αq
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::PrecondDot1, pcN, kNGroups);
      fullBarrier(ctx, chunkCb);
      // NEW rz into SCAL[0], rr into SCAL[5]; cg_scalar mode 1 must run IMMEDIATELY after —
      // it divides SCAL[0]/SCAL[1] then rotates SCAL[1] ← SCAL[0] (the contract's ordering
      // subtlety).
      dispatchKernel(chunkCb, ctx, CgKernel::Dot2, CgPush{n32, 1, kSlotRz, kSlotRr}, 1);
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::Scalar, CgPush{n32, 1, 0, 0}, 1);  // β + rotate
      fullBarrier(ctx, chunkCb);
      dispatchKernel(chunkCb, ctx, CgKernel::UpdateP, pcN, kNGroups);    // p = z + βp
      fullBarrier(ctx, chunkCb);
    }
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(chunkCb, SCAL.buffer, rrStaging.buffer, 1, &rrCopy);
    if (useTimestamps)
      ctx.fn().vkCmdWriteTimestamp(chunkCb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, ctx.queryPool(), 1);
    ctx.fn().vkEndCommandBuffer(chunkCb);
  }

  // ---- record: final (honest true residual + full-field X readback) --------------------------
  {
    ctx.fn().vkBeginCommandBuffer(finalCb, &beginOnce);
    ctx.fn().vkCmdBindDescriptorSets(finalCb, VK_PIPELINE_BIND_POINT_COMPUTE, ctx.pipelineLayout(), 0, 1,
                            &descriptorSet_, 0, nullptr);
    const CgPush pcN{n32, 0, 0, 0};
    dispatchKernel(finalCb, ctx, CgKernel::TrueResidual, pcN, kNGroups);  // (b − A·x)² partials
    fullBarrier(ctx, finalCb);
    dispatchKernel(finalCb, ctx, CgKernel::Dot2, CgPush{n32, 0, kSlotRr, 0}, 1);
    fullBarrier(ctx, finalCb);
    VkBufferCopy rrCopy{kRrOffset, 0, sizeof(double)};
    ctx.fn().vkCmdCopyBuffer(finalCb, SCAL.buffer, rrStaging.buffer, 1, &rrCopy);
    VkBufferCopy xCopy{0, 0, vecBytes};
    ctx.fn().vkCmdCopyBuffer(finalCb, X.buffer, xStaging.buffer, 1, &xCopy);
    ctx.fn().vkEndCommandBuffer(finalCb);
  }

  // ---- run: init → rr(0) --------------------------------------------------------------------
  VkResult vr = ctx.submitAndWait(initCb);
  if (vr != VK_SUCCESS) {
    reason = "init submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  auto readRr = [&]() {
    vmaInvalidateAllocation(ctx.allocator(), rrStaging.allocation, 0, VK_WHOLE_SIZE);
    double rr = 0.0;
    std::memcpy(&rr, rrStaging.mapped, sizeof(double));
    return rr;
  };
  double relRes = std::sqrt(readRr()) / bNorm;
  sol.residualHistory.push_back(relRes);
  if (relRes <= tolerance) {
    // Converged at the initial guess (CPU parity: finish(true, 0, relRes)). X still holds x0.
    finish(A.x0.data(), true, 0, relRes, std::string());
    auto field = std::make_shared<GpuFieldHandle>();
    field->context = ctx_;
    field->x = X;
    X = GpuBuffer{};  // ownership moved to the handle (SolveScope must not free it)
    field->n = n;
    field->active = A.active;
    lastField_ = std::move(field);
    return true;
  }

  // ---- run: chunks of K iterations, convergence test ONLY at chunk boundaries ----------------
  int64_t it = 0;
  bool converged = false;
  bool nonFinite = false;
  while (it < maxIterations) {
    vr = ctx.submitAndWait(chunkCb);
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
  vr = ctx.submitAndWait(finalCb);
  if (vr != VK_SUCCESS) {
    reason = "final submit failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  const double trueRelRes = std::sqrt(readRr()) / bNorm;
  vmaInvalidateAllocation(ctx.allocator(), xStaging.allocation, 0, VK_WHOLE_SIZE);
  const double* x = static_cast<const double*>(xStaging.mapped);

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
  auto field = std::make_shared<GpuFieldHandle>();
  field->context = ctx_;
  field->x = X;
  X = GpuBuffer{};  // ownership moved to the handle (SolveScope must not free it)
  field->n = n;
  field->active = A.active;
  lastField_ = std::move(field);
  return true;
}

}  // namespace vk
}  // namespace cryo::conduction
