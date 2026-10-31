#include "cryo/adaptive_gpu.hpp"
#ifdef CRYO_HAS_VULKAN
#include "vk/csr_gpu.hpp"
#endif
namespace cryo::conduction::adaptive {
#ifndef CRYO_HAS_VULKAN
namespace {
class Unavailable final:public DiffusionExecutionBackend {
 public:
  DiffusionLinearResult solve(const DiffusionCsr&,const DiffusionLimits&,double,
      const std::function<bool()>& cancelled) override {
    DiffusionLinearResult result;result.status=cancelled&&cancelled()?DiffusionStatus::Cancelled:DiffusionStatus::NotConverged;
    result.message="Adaptive GPU unavailable: this build has no Vulkan executor.";return result;
  }
};
}
#endif
std::shared_ptr<DiffusionExecutionBackend> makeAdaptiveGpuExecutionBackend() {
#ifdef CRYO_HAS_VULKAN
  return vk::makeCsrGpuExecutionBackend();
#else
  return std::make_shared<Unavailable>();
#endif
}
}
