// ============================================================================================
// tests/gpu_context_coexist_test.cpp — the per-context-dispatch coexistence gate.
//
// The historical constraint (workshop_renderer.hpp / the retired window_app.cpp note) was that
// creating the conduction Vulkan context while a volk-driven device is alive rewrites volk's
// process-GLOBAL dispatch tables out from under it. vk/context.hpp retired that constraint by
// loading every conduction entry point privately from the OS loader. This test pins the fix:
//
//   1. Stand up a "window-style" Vulkan instance + device THROUGH VOLK (exactly how GpuWindow
//      drives rendering) and snapshot a representative set of volk's global function pointers.
//   2. Create the conduction GPU backend and run TWO solves (creation + reuse) WHILE that
//      volk device is alive; check the solution against the CPU engine.
//   3. Assert every snapshotted volk global is BIT-IDENTICAL and the volk device still
//      responds (vkDeviceWaitIdle through the globals) — after the solves AND after the
//      backend is destroyed.
//
// Skips 125 (ctest SKIP_RETURN_CODE) when no Vulkan runtime / no shaderFloat64 device exists.
// ============================================================================================
#include <volk.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/adaptive_gpu.hpp"
#include "gpu_test_util.hpp"

namespace {

int failures = 0;
void check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    failures++;
  } else {
    std::printf("ok:   %s\n", what);
  }
}

[[noreturn]] void skip(const char* why) {
  std::printf("[gpu] SKIP: %s\n", why);
  std::fflush(stdout);
  std::exit(125);
}

// A 16x16x16 all-solid slab: Robin cooling on the top layer, uniform Neumann load on the
// bottom layer — the conduction_anchor_test shape, small enough to solve in milliseconds.
cryo::conduction::ConductionProblem slabProblem(std::vector<uint8_t>& solidStorage) {
  cryo::conduction::ConductionProblem p;
  p.nx = 16;
  p.ny = 16;
  p.nz = 16;
  p.dx = 1e-3;
  p.k = 390.0;
  p.tolerance = 1e-9;
  p.maxIterations = 5000;
  const int64_t total = p.nx * p.ny * p.nz;
  solidStorage.assign(static_cast<size_t>(total), 1);
  p.solid = std::make_shared<const std::vector<uint8_t>>(solidStorage);
  const int64_t nxny = p.nx * p.ny;
  for (int64_t j = 0; j < p.ny; j++) {
    for (int64_t i = 0; i < p.nx; i++) {
      const int64_t top = i + p.nx * j + nxny * (p.nz - 1);
      p.robin.push_back({top, 5000.0, 250.0});
      const int64_t bottom = i + p.nx * j;
      p.neumann.push_back({bottom, 200.0 / (16.0 * 16.0)});
    }
  }
  return p;
}

}  // namespace

int main() {
  // ---- 1. the "window": a volk-driven instance + device (GpuWindow's exact idiom) ----------
  if (volkInitialize() != VK_SUCCESS) skip("no loadable Vulkan runtime for the volk window");

  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "coexist-window-stub";
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  VkInstance windowInstance = VK_NULL_HANDLE;
  if (vkCreateInstance(&ici, nullptr, &windowInstance) != VK_SUCCESS)
    skip("vkCreateInstance failed for the volk window stub");
  volkLoadInstance(windowInstance);

  uint32_t nPhys = 0;
  vkEnumeratePhysicalDevices(windowInstance, &nPhys, nullptr);
  if (nPhys == 0) skip("no physical devices for the volk window stub");
  std::vector<VkPhysicalDevice> phys(nPhys);
  vkEnumeratePhysicalDevices(windowInstance, &nPhys, phys.data());

  uint32_t family = 0;
  {
    uint32_t nqf = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys[0], &nqf, nullptr);
    if (nqf == 0) skip("no queue families on device 0");
  }
  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{};
  qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queueFamilyIndex = family;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  VkDeviceCreateInfo dci{};
  dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  VkDevice windowDevice = VK_NULL_HANDLE;
  if (vkCreateDevice(phys[0], &dci, nullptr, &windowDevice) != VK_SUCCESS)
    skip("vkCreateDevice failed for the volk window stub");
  volkLoadDevice(windowDevice);  // volk globals now belong to the "window" — the render loop

  // Snapshot of volk's global dispatch — any change means the conduction lane clobbered the
  // render loop's tables (the pre-fix failure mode).
  struct Snapshot {
    PFN_vkGetDeviceQueue getDeviceQueue;
    PFN_vkQueueSubmit queueSubmit;
    PFN_vkCreateFence createFence;
    PFN_vkDeviceWaitIdle deviceWaitIdle;
    PFN_vkAllocateCommandBuffers allocateCommandBuffers;
    PFN_vkGetDeviceProcAddr getDeviceProcAddr;
    PFN_vkCmdDispatch cmdDispatch;
    PFN_vkGetInstanceProcAddr getInstanceProcAddr;
  };
  const Snapshot before{vkGetDeviceQueue,          vkQueueSubmit,      vkCreateFence,
                        vkDeviceWaitIdle,          vkAllocateCommandBuffers,
                        vkGetDeviceProcAddr,       vkCmdDispatch,      vkGetInstanceProcAddr};
  auto snapshotUnchanged = [&]() {
    return before.getDeviceQueue == vkGetDeviceQueue && before.queueSubmit == vkQueueSubmit &&
           before.createFence == vkCreateFence && before.deviceWaitIdle == vkDeviceWaitIdle &&
           before.allocateCommandBuffers == vkAllocateCommandBuffers &&
           before.getDeviceProcAddr == vkGetDeviceProcAddr &&
           before.cmdDispatch == vkCmdDispatch &&
           before.getInstanceProcAddr == vkGetInstanceProcAddr;
  };

  // ---- 2. the conduction backend, created + used WHILE the volk device is alive -------------
  {
    std::unique_ptr<cryo::conduction::vk::GpuBackend> gpu = cryo::testing::acquireGpuBackendOrSkip();

    std::vector<uint8_t> solidStorage;
    const cryo::conduction::ConductionProblem problem = slabProblem(solidStorage);
    const cryo::conduction::ConductionSolution cpu =
        cryo::conduction::solveConduction(problem, 4);
    check(cpu.ok, "CPU reference solve converged");

    for (int pass = 0; pass < 2; pass++) {  // creation + context reuse
      const cryo::conduction::ConductionSolution sol = gpu->solve(problem, 0);
      check(sol.ok, pass == 0 ? "GPU solve (context creation) converged"
                              : "GPU solve (context reuse) converged");
      check(gpu->fallbackReason().empty(), "GPU solve did not silently fall back to CPU");
      double worst = 0.0;
      for (size_t i = 0; i < sol.T.size(); i++) {
        const double a = sol.T[i];
        const double b = cpu.T[i];
        if (std::isnan(a) != std::isnan(b)) worst = 1e9;
        else if (!std::isnan(a)) worst = std::max(worst, std::abs(a - b));
      }
      std::printf("[gpu] coexist pass %d: worst |dT| vs CPU = %.3e K\n", pass, worst);
      check(worst <= 1e-6, "GPU field matches the CPU engine (<= 1e-6 K)");
      check(snapshotUnchanged(), "volk global dispatch is bit-identical after the GPU solve");
      check(vkDeviceWaitIdle(windowDevice) == VK_SUCCESS,
            "the volk window device still responds through the untouched globals");
    }
  }  // backend destroyed here — its device/instance teardown must not touch volk either

  {
    auto csr=cryo::conduction::adaptive::makeAdaptiveGpuExecutionBackend();
    cryo::conduction::adaptive::DiffusionCsr problem;
    problem.rowOffsets={0,2,4};problem.columns={0,1,0,1};problem.values={2,-1,-1,2};problem.rhs={1,0};
    for(int pass=0;pass<2;++pass) {
      const auto solved=csr->solve(problem,{},1e-10,{});
      check(solved.status==cryo::conduction::adaptive::DiffusionStatus::Complete&&solved.freeTemperature.size()==2,
            "Adaptive CSR GPU solves while volk window device remains alive");
      check(snapshotUnchanged(),"CSR context creation and solve preserve every snapshotted volk dispatch");
      check(vkDeviceWaitIdle(windowDevice)==VK_SUCCESS,"volk window remains usable after CSR dispatch");
    }
  }

  // ---- 3. after backend destruction ----------------------------------------------------------
  check(snapshotUnchanged(), "volk global dispatch is bit-identical after backend destruction");
  check(vkDeviceWaitIdle(windowDevice) == VK_SUCCESS,
        "the volk window device still responds after backend destruction");

  vkDestroyDevice(windowDevice, nullptr);
  vkDestroyInstance(windowInstance, nullptr);

  if (failures != 0) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("all coexistence checks passed\n");
  return 0;
}
