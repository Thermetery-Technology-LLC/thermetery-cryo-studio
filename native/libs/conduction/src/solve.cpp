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
#include "cryo/conduction.hpp"

#ifdef CRYO_HAS_VULKAN
#include "vk/cg_gpu.hpp"
#endif

namespace cryo::conduction {

ConductionSolution solveConduction(const ConductionProblem& problem, int threadCount) {
  AssembledSystem A = assemble(problem);
  if (A.earlyOut) return A.solution;
  return solveAssembled(A, problem, threadCount);
}

namespace {

class CpuBackend final : public ConductionBackend {
 public:
  explicit CpuBackend(std::string fallbackReason = {}) : reason_(std::move(fallbackReason)) {}
  ConductionSolution solve(const ConductionProblem& problem, int threadCount) override {
    return solveConduction(problem, threadCount);
  }
  const char* kind() const override { return "cpu"; }
  std::string describe() const override {
    return reason_.empty() ? std::string("cpu") : "cpu — " + reason_;
  }
  const std::string& fallbackReason() const override { return reason_; }

 private:
  std::string reason_;  ///< empty when CPU was the requested preference.
};

}  // namespace

std::unique_ptr<ConductionBackend> makeConductionBackend(BackendPreference preference) {
  if (preference == BackendPreference::Cpu) return std::make_unique<CpuBackend>();
#ifdef CRYO_HAS_VULKAN
  std::string reason;
  if (std::unique_ptr<vk::GpuBackend> gpu = vk::makeGpuBackend(reason)) return gpu;
  return std::make_unique<CpuBackend>("gpu unavailable: " + reason);
#else
  return std::make_unique<CpuBackend>(
      "gpu unavailable: built without Vulkan (CRYO_BUILD_GPU=OFF)");
#endif
}

}  // namespace cryo::conduction
