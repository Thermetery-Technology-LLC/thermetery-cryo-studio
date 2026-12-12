// ============================================================================================
// solve.cpp — solveConduction() top-level + the makeConductionBackend() factory (D-N6).
//
// solveConduction(): assemble the system, then run the deterministic CPU PCG (or return the
// assembly's early-out solution). Mirrors the structure of fdm.ts solveConduction: the front
// half is assembly (assemble.cpp), the back half is the PCG loop (cg_cpu.cpp), and the
// early-return singular/all-excluded paths short-circuit before the solve.
//
// makeConductionBackend(): the N1.3 degradation ladder — Gpu preference attempts the Vulkan
// context (OS-loader per-context dispatch → shaderFloat64 device → committed SPIR-V
// pipelines); ANY failure degrades to
// the N1.2 CPU engine with a human-readable fallbackReason(). Cpu preference is the forced
// mode the CPU test suites use. The CPU floor always ships.
// ============================================================================================
#include <string>

#include "assemble.hpp"
#include "cg_cpu.hpp"
#include "cpu_threads.hpp"
#include "default_threads_backend.hpp"
#include "cryo/conduction.hpp"
#include "cryo/adaptive_diffusion.hpp"
#include "thread_pool.hpp"

#include <memory>
#include <mutex>
#include <atomic>
#include <utility>

#ifdef CRYO_HAS_VULKAN
#include "vk/cg_gpu.hpp"
#endif

namespace cryo::conduction {

ConductionSolution solveConduction(const ConductionProblem& problem, int threadCount) {
  // Preserve the old early-out behavior: malformed/singular inputs return from assembly before
  // any worker is created. A successful standalone solve then owns one ephemeral pool.
  AssembledSystem A = assemble(problem);
  if (A.earlyOut) return A.solution;
  ThreadPool pool(static_cast<int>(resolveCpuThreadCount(threadCount, A.n)));
  return solveAssembled(A, problem, pool);
}

namespace {
class UnavailableAdaptiveExecution final : public adaptive::DiffusionExecutionBackend {
 public:
  explicit UnavailableAdaptiveExecution(std::string reason):reason_(std::move(reason)){}
  adaptive::DiffusionLinearResult solve(const adaptive::DiffusionCsr&,const adaptive::DiffusionLimits&,
      double,const std::function<bool()>& cancelled) override {
    adaptive::DiffusionLinearResult result;
    result.status=cancelled&&cancelled()?adaptive::DiffusionStatus::Cancelled:adaptive::DiffusionStatus::NotConverged;
    result.message=reason_;return result;
  }
 private:std::string reason_;
};

class CpuBackend final : public ConductionBackend {
 public:
  explicit CpuBackend(std::string fallbackReason = {}, int defaultThreads = 0)
      : reason_(std::move(fallbackReason)), defaultThreads_(defaultThreads) {}
  ConductionSolution solve(const ConductionProblem& problem, int threadCount) override {
    // Assembly is immutable/local, so concurrent callers need not wait for it (the topology
    // cache serializes only its snapshot swap internally). The retained pool and scratch
    // workspace require serialization, including releasing scratch after an early-out.
    AssembledSystem A = asmCache_.assemble(problem);
    // ThreadPool has one mutable job slot, so serialize a shared backend's calls. This also
    // makes changing width atomic with respect to the solve that uses the replacement pool.
    std::lock_guard<std::mutex> lock(solveMutex_);
    if (A.earlyOut) {
      workspace_ = CpuWorkspace{};
      return A.solution;
    }
    const unsigned requestedWidth =
        resolveCpuThreadCount(threadCount > 0 ? threadCount : defaultThreads_, A.n);
    if (!pool_ || pool_->size() != requestedWidth)
      pool_ = std::make_unique<ThreadPool>(static_cast<int>(requestedWidth));
    lastWidth_.store(requestedWidth, std::memory_order_relaxed);
    // E19 run window: the set-up poll (both residuals NaN), before the workspace is touched.
    // It runs under solveMutex_, so the monitor must not call back into this backend.
    if (monitor_) {
      SolveIteration setup;
      setup.maxIterations = problem.maxIterations;
      setup.tolerance = problem.tolerance;
      monitor_(setup);
    }
    return solveAssembled(A, problem, *pool_, workspace_, monitor_ ? &monitor_ : nullptr);
  }
  const char* kind() const override { return "cpu"; }
  std::string describe() const override {
    const unsigned actual = lastWidth_.load(std::memory_order_relaxed);
    const std::string width = actual > 0 ? std::to_string(actual) + " threads"
                                    : (defaultThreads_ > 0 ? std::to_string(defaultThreads_) + " threads"
                                                           : "auto threads");
    return "cpu (" + width + ")" + (reason_.empty() ? std::string() : " — " + reason_);
  }
  const std::string& fallbackReason() const override { return reason_; }
  std::shared_ptr<adaptive::DiffusionExecutionBackend> adaptiveExecution() override {
    if(reason_.empty())return {};
    std::lock_guard<std::mutex> lock(solveMutex_);
    if(!adaptive_)adaptive_=std::make_shared<UnavailableAdaptiveExecution>(reason_);
    return adaptive_;
  }
  // E19 no-cap: the PCG workspace and the assembly topology cache outlive a solve.
  std::uint64_t retainedHostBytes() const override {
    std::uint64_t total = asmCache_.retainedBytes();
    std::lock_guard<std::mutex> lock(solveMutex_);
    for (const std::vector<double>* v : {&workspace_.x, &workspace_.r, &workspace_.z, &workspace_.p, &workspace_.q})
      total += static_cast<std::uint64_t>(v->capacity()) * sizeof(double);
    return total;
  }
  void releaseRetained() override {
    std::lock_guard<std::mutex> lock(solveMutex_);
    workspace_ = CpuWorkspace{};
    asmCache_.clear();
  }
  void setSolveMonitor(SolveMonitor monitor) override {
    std::lock_guard<std::mutex> lock(solveMutex_);
    monitor_ = std::move(monitor);
  }

 private:
  std::string reason_;  ///< empty when CPU was the requested preference.
  int defaultThreads_{0};
  std::atomic<unsigned> lastWidth_{0};
  // Retained for a transient march (seed + many BE steps). Replaced only after the effective
  // requested width changes, while the mutex guarantees no worker observes a torn lifetime.
  std::unique_ptr<ThreadPool> pool_;
  CpuWorkspace workspace_;
  mutable std::mutex solveMutex_;
  AssemblyCache asmCache_;  ///< topology reuse across this backend's solves (byte-neutral).
  std::shared_ptr<adaptive::DiffusionExecutionBackend> adaptive_;
  SolveMonitor monitor_;  ///< E19 run window; read by solve() under solveMutex_.
};

// A GPU still owns its normal device buffers and publication handle. The configured CPU
// width is forwarded solely for a failure fallback; positive per-call widths take priority.
class DefaultThreadsBackend final : public ConductionBackend {
 public:
  DefaultThreadsBackend(std::unique_ptr<ConductionBackend> backend, int threads)
      : backend_(std::move(backend)), threads_(threads) {}
  ConductionSolution solve(const ConductionProblem& problem, int threadCount) override {
    return backend_->solve(problem, threadCount > 0 ? threadCount : threads_);
  }
  const char* kind() const override { return backend_->kind(); }
  std::string describe() const override { return backend_->describe(); }
  const std::string& fallbackReason() const override { return backend_->fallbackReason(); }
  std::shared_ptr<GpuFieldHandle> lastField() const override { return backend_->lastField(); }
  std::shared_ptr<adaptive::DiffusionExecutionBackend> adaptiveExecution() override { return backend_->adaptiveExecution(); }
  void setHostHeadroom(std::optional<std::uint64_t> bytes) override { backend_->setHostHeadroom(bytes); }
  std::uint64_t retainedHostBytes() const override { return backend_->retainedHostBytes(); }
  void releaseRetained() override { backend_->releaseRetained(); }
  void setSolveMonitor(SolveMonitor monitor) override { backend_->setSolveMonitor(std::move(monitor)); }

 private:
  std::unique_ptr<ConductionBackend> backend_;
  int threads_;
};

}  // namespace

std::unique_ptr<ConductionBackend> wrapWithDefaultThreads(std::unique_ptr<ConductionBackend> backend,
                                                          int threads) {
  return std::make_unique<DefaultThreadsBackend>(std::move(backend), threads);
}

std::vector<ConductionDevice> listConductionDevices() {
#ifdef CRYO_HAS_VULKAN
  return vk::CgContext::listDevices();
#else
  return {};
#endif
}

std::unique_ptr<ConductionBackend> makeConductionBackend(BackendPreference preference,
                                                       int cpuThreadCount,
                                                       const std::string& preferredDeviceId) {
  if (preference == BackendPreference::Cpu)
    return std::make_unique<CpuBackend>(std::string(), cpuThreadCount);
#ifdef CRYO_HAS_VULKAN
  std::string reason;
  if (std::unique_ptr<vk::GpuBackend> gpu = vk::makeGpuBackend(reason, {}, preferredDeviceId)) {
    if (cpuThreadCount > 0) return wrapWithDefaultThreads(std::move(gpu), cpuThreadCount);
    return gpu;
  }
#else
  const std::string reason = "built without Vulkan (CRYO_BUILD_GPU=OFF)";
#endif
  const std::string requested = preferredDeviceId.empty() ? "" : " (requested device " + preferredDeviceId + ")";
  return std::make_unique<CpuBackend>("gpu unavailable" + requested + ": " + reason, cpuThreadCount);
}

}  // namespace cryo::conduction
