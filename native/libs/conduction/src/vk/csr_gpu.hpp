#pragma once
#include "cryo/adaptive_diffusion.hpp"
namespace cryo::conduction::vk {
std::shared_ptr<adaptive::DiffusionExecutionBackend> makeCsrGpuExecutionBackend(const std::string& preferredDeviceId = {});
}
