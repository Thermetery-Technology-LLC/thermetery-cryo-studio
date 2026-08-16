// ============================================================================================
// gpu_cg_determinism_test.cpp (label gpu) — the GPU byte-identity gate (D-N5/D-N6).
//
// The CPU determinism suite's problem apart from a tighter tolerance (50×40×6
// checkerboard-void slab):
//   (1) in-process: two solves on ONE backend → memcmp-identical T[] bytes AND identical
//       chunk-boundary residualHistory bytes;
//   (2) cross-process: the test re-executes ITSELF (CreateProcess on Windows, std::system
//       elsewhere) with the CRYO_GPU_DET_CHILD env var pointing at a temp file; the child
//       solves once, writes the raw T[] bytes, and the parent bit-compares (the N0.1 probe's
//       cross-process pattern).
//
// On any mismatch the FIRST differing element and its ulp distance are printed (the
// determinism rulebook's stuck-report numbers) — gates are never loosened here.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::acquireGpuBackendOrSkip;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::ulpDistance;

namespace {

// The CPU determinism suite's problem (conduction_determinism_test.cpp), verbatim APART FROM
// the tolerance (see below): internal voids exercise renumbering; enough cells for several
// chunks.
ConductionProblem makeProblem() {
  const int64_t nx = 50, ny = 40, nz = 6;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  const int64_t total = nx * ny * nz;
  std::vector<uint8_t> solid(static_cast<size_t>(total), 1);  // frozen into `prob` below

  const int64_t nxny = nx * ny;
  for (int64_t j = 5; j < ny - 5; j += 7) {
    for (int64_t i = 5; i < nx - 5; i += 9) {
      const int64_t idx = i + nx * j + nxny * 3;
      solid[static_cast<size_t>(idx)] = 0;
    }
  }
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      const int64_t idx = i + nx * j + nxny * (nz - 1);
      if (solid[static_cast<size_t>(idx)] == 1) prob.robin.push_back({idx, 4200.0, 250.0});
    }
  }
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::move(solid));
  double per = 220.0 / 100.0;
  int64_t placed = 0;
  for (int64_t j = 10; j < ny - 10 && placed < 100; ++j) {
    for (int64_t i = 10; i < nx - 10 && placed < 100; ++i) {
      prob.neumann.push_back({i + nx * j, per});
      ++placed;
    }
  }
  prob.tolerance = 1e-10;  // tighter than the CPU twin's 1e-8 as PRECAUTIONARY headroom for
                           // stronger future preconditioners (multigrid follow-up, chunk
                           // K=25) against the multi-chunk precondition below (iterations >
                           // kChunkIterations). Measured on this rig: cheb k=3/α=30 takes 150
                           // iterations = 3 chunks at BOTH 1e-8 and 1e-10 (same chunk-boundary
                           // exit), so today the tightening changes no emitted byte. Test-RIG
                           // change only; the byte-identity gates are untouched.
  prob.maxIterations = 5000;
  return prob;
}

// memcmp equality; on mismatch report the FIRST differing element + ulp distance.
bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b, const char* what) {
  if (a.size() != b.size()) {
    std::printf("[gpu] %s: size mismatch %zu vs %zu\n", what, a.size(), b.size());
    return false;
  }
  if (a.empty()) return true;
  if (std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0) return true;
  for (size_t i = 0; i < a.size(); ++i) {
    uint64_t ba = 0, bb = 0;
    std::memcpy(&ba, &a[i], 8);
    std::memcpy(&bb, &b[i], 8);
    if (ba != bb) {
      std::printf("[gpu] %s: FIRST diff at [%zu]: %.17g (0x%016llx) vs %.17g (0x%016llx), "
                  "ulp distance %lld\n",
                  what, i, a[i], static_cast<unsigned long long>(ba), b[i],
                  static_cast<unsigned long long>(bb),
                  static_cast<long long>(ulpDistance(a[i], b[i])));
      break;
    }
  }
  return false;
}

// Child mode: solve once, dump raw T[] bytes to the file named by CRYO_GPU_DET_CHILD, exit.
int runChild(const char* outPath) {
  std::unique_ptr<vk::GpuBackend> gpu = acquireGpuBackendOrSkip();  // exits 125 if no device
  const ConductionSolution sol = gpu->solve(makeProblem());
  if (!sol.ok) {
    std::fprintf(stderr, "child: GPU solve failed: %s\n", sol.error.c_str());
    return 1;
  }
  // On-device check (mirrors the gpu_cg_mg_test child): a transient device hiccup degrades the
  // solve to the CPU engine and the dumped CPU bytes would masquerade as a determinism
  // violation. A degraded child is an infra failure, not a sample.
  if (!gpu->fallbackReason().empty()) {
    std::fprintf(stderr, "child: solve degraded to CPU (%s) — not a determinism sample\n",
                 gpu->fallbackReason().c_str());
    return 1;
  }
  std::ofstream f(outPath, std::ios::binary);
  if (!f.is_open()) {
    std::fprintf(stderr, "child: cannot open %s\n", outPath);
    return 1;
  }
  f.write(reinterpret_cast<const char*>(sol.T.data()),
          static_cast<std::streamsize>(sol.T.size() * sizeof(double)));
  const bool ok = f.good();
  f.close();
  return ok ? 0 : 1;
}

// Re-execute this binary with CRYO_GPU_DET_CHILD set. Returns the child exit code (-1 = spawn
// failure). CreateProcess on Windows (no cmd.exe quoting pitfalls); std::system elsewhere.
int spawnChild(const char* exePath, const std::string& outPath) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA("CRYO_GPU_DET_CHILD", outPath.c_str());
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessA(exePath, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                      &pi)) {
    SetEnvironmentVariableA("CRYO_GPU_DET_CHILD", nullptr);
    return -1;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  SetEnvironmentVariableA("CRYO_GPU_DET_CHILD", nullptr);
  return static_cast<int>(code);
#else
  setenv("CRYO_GPU_DET_CHILD", outPath.c_str(), 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv("CRYO_GPU_DET_CHILD");
  return rc;
#endif
}

std::string ownExePath(const char* argv0) {
#ifdef _WIN32
  char buf[MAX_PATH];
  const DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
  if (len > 0 && len < MAX_PATH) return std::string(buf, len);
#endif
  return argv0 ? std::string(argv0) : std::string();
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  if (const char* childOut = std::getenv("CRYO_GPU_DET_CHILD"); childOut && childOut[0])
    return runChild(childOut);

  try {
    std::unique_ptr<vk::GpuBackend> gpu = acquireGpuBackendOrSkip();
    const ConductionProblem prob = makeProblem();

    // (1) in-process rerun byte-identity (same backend, same device, two solves).
    const ConductionSolution s1 = gpu->solve(prob);
    const ConductionSolution s2 = gpu->solve(prob);
    check(s1.ok, "solve #1 converged", s1.error);
    check(s2.ok, "solve #2 converged", s2.error);
    check(gpu->fallbackReason().empty(), "GPU ran on-device", gpu->fallbackReason());
    check(s1.iterations > vk::kChunkIterations,
          "non-trivial chunk count (iterations=" + std::to_string(s1.iterations) + ")");
    check(bytesEqual(s1.T, s2.T, "in-process T[]"), "T[] byte-identical across in-process reruns");
    check(bytesEqual(s1.residualHistory, s2.residualHistory, "in-process residualHistory"),
          "chunk-boundary residual history byte-identical across in-process reruns");
    check(s1.iterations == s2.iterations, "iteration count identical across reruns");
    check(s1.residual == s2.residual, "final (true) residual byte-identical across reruns");

    // (2) cross-process byte-identity (fresh process, fresh context, same device pick).
    const std::string exe = ownExePath(argv[0]);
    check(!exe.empty(), "own executable path resolvable");
    const std::string outPath = "gpu_cg_det_child_T.bin";
    const int rc = spawnChild(exe.c_str(), outPath);
    check(rc == 0, "child re-execution succeeded", "exit code " + std::to_string(rc));
    if (rc == 0) {
      std::ifstream f(outPath, std::ios::binary | std::ios::ate);
      check(f.is_open(), "child T[] dump readable");
      if (f.is_open()) {
        const std::streamoff sz = f.tellg();
        const std::streamoff want =
            static_cast<std::streamoff>(s1.T.size() * sizeof(double));
        // Confirm the dump is exactly the expected length (no short file / no trailing bytes).
        check(sz == want, "child T[] dump has the exact length",
              std::to_string(static_cast<long long>(sz)) + " vs expected " +
                  std::to_string(static_cast<long long>(want)));
        if (sz == want) {
          std::vector<double> childT(s1.T.size(), 0.0);
          f.seekg(0);
          f.read(reinterpret_cast<char*>(childT.data()), sz);
          check(f.good(), "child T[] dump fully read");
          check(bytesEqual(s1.T, childT, "cross-process T[]"),
                "T[] byte-identical across processes");
        }
        f.close();
      }
      std::remove(outPath.c_str());
    }
    std::printf("[gpu] determinism: iterations=%lld (chunk-quantized), rerun + cross-process "
                "bit-compare done\n",
                static_cast<long long>(s1.iterations));
  } catch (const std::exception& ex) {
    fail("gpu_cg_determinism_test threw", ex.what());
  }
  return exitCode();
}
