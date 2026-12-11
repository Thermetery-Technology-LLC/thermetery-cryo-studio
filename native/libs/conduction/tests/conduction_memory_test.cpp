// cpu::memory_model — the Uniform memory model of cryo/conduction_memory.hpp: its pinned
// constants, the evidence table of every measured run, and the GPU arena plan checks.
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include "cryo/conduction_memory.hpp"
#include "golden.hpp"

using namespace cryo::conduction::memory;
using cryo::testing::check;

namespace {

constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint64_t kKiB = 1024;

bool contains(const std::optional<std::string>& s, const std::string& what) {
  return s && s->find(what) != std::string::npos;
}

// One measured run. measuredBytes is peak RSS (kB x 1024) on the Spark, or the Windows figure
// in bytes as reported. Counts come from each run's dump (result.grid and result.solid).
struct Measured {
  const char* name;
  std::uint64_t total;
  std::uint64_t solid;
  std::uint64_t measuredBytes;
};

// Sources, under /home/jiachengliu/e19-scratch/: w3c/w3c-report.md (W3c), w5/confirm/confirm.log
// (confirm), windows-reports.md (Windows). Every run wrote the dump JSON.
constexpr Measured kCpuRuns[] = {
    {"r8-probe-0p25-t1", 2'304'000, 1'607'680, 363'504 * kKiB},           // W3c :33
    {"r8-probe-0p25-tN", 2'304'000, 1'607'680, 371'924 * kKiB},           // W3c :34
    {"r9-probe-0p175-tN", 6'823'642, 4'732'838, 1'027'160 * kKiB},        // W3c :35
    {"r9-probe-0p175-t1", 6'823'642, 4'732'838, 999'980 * kKiB},          // W3c :36
    {"r1-waterblock-0p125-tN", 4'915'200, 4'341'760, 1'101'972 * kKiB},   // W3c :37
    {"r2-404a-0p17-tN", 5'981'232, 4'744'274, 943'268 * kKiB},            // W3c :38
    {"r3-parallel-0p2-tN", 6'000'000, 4'880'000, 1'290'936 * kKiB},       // W3c :39 (tightest)
    {"r4-serpentine-0p2-tN", 6'000'000, 4'852'000, 1'273'204 * kKiB},     // W3c :40
    {"r5-tec-0p175-tN", 7'236'858, 4'547'617, 987'320 * kKiB},            // W3c :41
    {"r6-sco2-0p125-tN", 4'915'200, 4'341'760, 1'102'644 * kKiB},         // W3c :42
    {"r7-404a-jet-0p17-tN", 5'981'232, 4'744'274, 944'648 * kKiB},        // W3c :43
    // confirm :19 (counts: same dump fa5e4fc1 as W3c r1, confirm :21)
    {"confirm w1-waterblock", 4'915'200, 4'341'760, 1'091'872 * kKiB},
    // confirm :20 (counts: same dump de586f3c as W3c r5, confirm :21)
    {"confirm w5-tec", 7'236'858, 4'547'617, 987'040 * kKiB},
    {"confirm p-probe-0.0001722", 7'186'259, 4'875'277, 1'062'484 * kKiB},  // confirm :26, :30
    {"confirm t-tec-0.0001696", 7'908'832, 4'995'757, 1'080'552 * kKiB},    // confirm :34, :37
    {"Windows T1 waterblock (peak working set)", 4'915'200, 4'341'760, 987'394'048},  // Windows :63
    {"Windows T2 tec (peak working set)", 7'236'858, 4'547'617, 946'466'816},         // Windows :64
    {"Windows probe 0.175 CPU (peak working set)", 6'823'642, 4'732'838,
     1'017'393'152},  // Windows :35-36
};

// GPU runs: the host figure must be covered by H + G, plus the device bytes of the arena on a
// unified device (GB10, llvmpipe). All are the per-face probe; n = solid.
struct MeasuredGpu {
  const char* name;
  std::uint64_t total;
  std::uint64_t solid;
  bool unified;
  std::uint64_t measuredBytes;
};
constexpr MeasuredGpu kGpuRuns[] = {
    {"GB10 g9-probe-0p175", 6'823'642, 4'732'838, true, 1'699'560 * kKiB},        // W3c :44
    {"GB10 p-probe-0.0001722", 7'186'259, 4'875'277, true, 1'744'828 * kKiB},     // confirm :29-30
    {"GB10 l-probe-0p25", 2'304'000, 1'607'680, true, 762'968 * kKiB},            // confirm :39, :42
    {"llvmpipe l-probe-0p25", 2'304'000, 1'607'680, true, 995'508 * kKiB},        // confirm :40, :42
    {"llvmpipe l-probe-0p175", 6'823'642, 4'732'838, true, 2'574'016 * kKiB},     // confirm :41-42
    {"llvmpipe only, 0.175", 6'823'642, 4'732'838, true, 2'539'836 * kKiB},       // confirm :45
    {"TITAN probe 0.175 (peak working set)", 6'823'642, 4'732'838, false, 1'686'122'496},  // Windows :37
    {"TITAN probe 0.175 (max private)", 6'823'642, 4'732'838, false, 2'498'179'072},       // Windows :37
};

DeviceLimits unlimited() { return DeviceLimits{}; }

}  // namespace

int main() {
  // ---- pinned constants ------------------------------------------------------------------------
  check(uniformHostBytes(1'000'000, 0) == 67'108'864ull + 24'000'000ull, "24 B per total cell + 64 MiB");
  check(uniformHostBytes(0, 1'000'000) == 67'108'864ull + 256'000'000ull, "256 B per solid cell + 64 MiB");
  check(uniformHostLowerBound(1'000'000) == 67'108'864ull + 24'000'000ull, "lower bound is S = 0");
  check(transientExtraBytes(1'000'000, 536'870'912) == 48'000'000ull + 536'870'912ull,
        "transient adds 48 B per total cell and the frame budget");
  check(gpuHostExtraBytes(1'000'000) == 536'870'912ull + 128'000'000ull,
        "GPU host extra is 512 MiB + 128 B per unknown");
  check(uniformHostBytes(kMax / 2, kMax / 2) == kMax && gpuHostExtraBytes(kMax) == kMax &&
            transientExtraBytes(kMax, 1) == kMax && uniformHostLowerBound(kMax) == kMax,
        "arithmetic saturates");

  // ---- lower bound <= estimate -----------------------------------------------------------------
  constexpr std::uint64_t kTotals[] = {0, 1, 1'000, 7'908'832, 864'000'000, 2'147'483'647};
  for (const std::uint64_t t : kTotals)
    for (const std::uint64_t s : {std::uint64_t{0}, std::uint64_t{1}, t / 2, t})
      check(uniformHostLowerBound(t) <= uniformHostBytes(t, s),
            "lower bound <= estimate at T " + std::to_string(t) + " S " + std::to_string(s));

  // ---- evidence: the estimate covers every measured run ----------------------------------------
  for (const Measured& r : kCpuRuns)
    check(uniformHostBytes(r.total, r.solid) >= r.measuredBytes,
          std::string("CPU estimate >= measured: ") + r.name,
          std::to_string(uniformHostBytes(r.total, r.solid)) + " < " +
              std::to_string(r.measuredBytes));
  for (const MeasuredGpu& r : kGpuRuns) {
    const auto plan = uniformGpuBuffers(r.solid, true, r.solid / 2, r.solid + r.solid / 2);
    std::uint64_t estimate = saturatingAdd(uniformHostBytes(r.total, r.solid), gpuHostExtraBytes(r.solid));
    if (r.unified) estimate = saturatingAdd(estimate, uniformGpuDeviceBytes(plan));
    check(estimate >= r.measuredBytes, std::string("GPU host estimate >= measured: ") + r.name,
          std::to_string(estimate) + " < " + std::to_string(r.measuredBytes));
  }
  // The TITAN figure the plan's ratio 1.035 is computed from.
  check(saturatingAdd(uniformHostBytes(6'823'642, 4'732'838), gpuHostExtraBytes(4'732'838)) ==
            2'585'156'976ull,
        "TITAN H + G at the 0.175 mm probe");

  // ---- the arena plan --------------------------------------------------------------------------
  {
    // Per-face device bytes: 242 n + PART + SCAL at the pre-hierarchy pools (n even).
    const std::uint64_t n = 4'732'838;
    check(uniformGpuDeviceBytes(uniformGpuBuffers(n, true, n / 2, n + n / 2)) == 1'145'363'564ull,
          "per-face device plan of the 0.175 mm probe");
    check(uniformGpuDeviceBytes(uniformGpuBuffers(1000, false, 500, 1500)) == 186'000ull + 16'768ull,
          "scalar device plan is 186 n + PART + SCAL");
    std::uint64_t upPerFace = 0, upScalar = 0;
    for (const auto& b : uniformGpuBuffers(1000, true, 0, 0))
      if (std::string(b.name) == "upStaging") upPerFace = b.bytes;
    for (const auto& b : uniformGpuBuffers(1000, false, 0, 0))
      if (std::string(b.name) == "upStaging") upScalar = b.bytes;
    check(upPerFace == 104'384 && upScalar == 48'384, "upStaging is 48n+384, plus 56n per-face");
  }

  constexpr std::uint64_t kLvpRange = 134'217'728;
  {
    DeviceLimits lim = unlimited();
    lim.maxStorageBufferRange = kLvpRange;
    const auto fires = checkUniformGpuPlan(uniformGpuBuffers(2'796'203, true, 1'398'101, 4'194'304), lim, {}, 0);
    check(fires && *fires ==
                       "Uniform GPU buffer GF needs 134217744 bytes; the device allows 134217728 "
                       "bytes per storage buffer (maxStorageBufferRange)",
          "per-face n 2,796,203 at 128 MiB names GF", fires.value_or("(passed)"));
    check(!checkUniformGpuPlan(uniformGpuBuffers(2'796'202, true, 1'398'101, 4'194'303), lim, {}, 0),
          "per-face n 2,796,202 at 128 MiB passes");
    const auto nb = checkUniformGpuPlan(uniformGpuBuffers(5'592'406, false, 2'796'203, 8'388'609), lim, {}, 0);
    check(contains(nb, "buffer NB needs 134217744 bytes"), "scalar n 5,592,406 names NB", nb.value_or("(passed)"));
    // Exactly at the range passes (the comparison is >, not >=).
    lim.maxStorageBufferRange = 48ull * 1'000'000;
    check(!checkUniformGpuPlan(uniformGpuBuffers(1'000'000, true, 500'000, 1'500'000), lim, {}, 0),
          "a storage buffer exactly at maxStorageBufferRange passes");
    lim.maxStorageBufferRange = 48ull * 1'000'000 - 1;
    check(contains(checkUniformGpuPlan(uniformGpuBuffers(1'000'000, true, 500'000, 1'500'000), lim, {}, 0),
                   "buffer GF needs 48000000 bytes"),
          "one byte under 48n names GF");
    // An explicit pool larger than the fine grid: MG_MULT (48 poolN) is over the range.
    lim.maxStorageBufferRange = kLvpRange;
    const auto mult = checkUniformGpuPlan(uniformGpuBuffers(1'000, false, 3'000'000, 1'000), lim, {}, 0);
    check(contains(mult, "buffer MG_MULT needs 144000000 bytes"), "explicit poolN names MG_MULT",
          mult.value_or("(passed)"));
    lim.maxStorageBufferRange = 4'294'967'295ull;
    const auto nb32 = checkUniformGpuPlan(
        uniformGpuBuffers(178'956'971, false, 89'478'485, 268'435'456), lim, {}, 0);
    check(contains(nb32, "buffer NB needs 4294967304 bytes; the device allows 4294967295 bytes per storage buffer"),
          "scalar n 178,956,971 at 2^32-1 names NB", nb32.value_or("(passed)"));
  }
  {
    // GB10's maxMemoryAllocationSize binds first on the per-face upStaging (104n + 384).
    DeviceLimits lim = unlimited();
    lim.maxStorageBufferRange = 4'294'967'295ull;
    lim.maxMemoryAllocationSize = 4'292'870'144ull;
    const auto up = checkUniformGpuPlan(
        uniformGpuBuffers(41'277'594, true, 20'638'797, 61'916'391), lim, {}, 0);
    check(up && *up ==
                    "Uniform GPU buffer upStaging needs 4292870160 bytes; the device allows "
                    "4292870144 bytes per allocation (maxMemoryAllocationSize)",
          "per-face upStaging fires at n 41,277,594", up.value_or("(passed)"));
    check(!checkUniformGpuPlan(uniformGpuBuffers(41'277'593, true, 20'638'796, 61'916'389), lim, {}, 0),
          "per-face n 41,277,593 passes");
    lim.maxMemoryAllocationSize = 104ull * 1000 + 384;
    check(!checkUniformGpuPlan(uniformGpuBuffers(1000, true, 500, 1500), lim, {}, 0),
          "an allocation exactly at maxMemoryAllocationSize passes");
    lim.maxMemoryAllocationSize = 104ull * 1000 + 383;
    check(contains(checkUniformGpuPlan(uniformGpuBuffers(1000, true, 500, 1500), lim, {}, 0),
                   "buffer upStaging needs 104384 bytes"),
          "staging one byte over maxMemoryAllocationSize names upStaging");
  }
  {
    // Device heap (discrete only) and host headroom (with device bytes on a unified device).
    const auto plan = uniformGpuBuffers(1'000'000, true, 500'000, 1'500'000);
    const std::uint64_t device = uniformGpuDeviceBytes(plan);
    const std::uint64_t extra = gpuHostExtraBytes(1'000'000);
    DeviceLimits lim = unlimited();
    check(device == 242'016'768ull, "per-face device plan at n 1,000,000 (a multiple of 9)");
    lim.deviceLocalHeapBytes = device / 9 * 10 - 1;  // 90% of it is device - 1
    const auto heap = checkUniformGpuPlan(plan, lim, {}, extra);
    check(heap && *heap == "the GPU arena needs 242016768 bytes of device memory; 90% of the "
                           "largest device-local heap is 242016767 bytes",
          "discrete device one byte over 90% of the heap", heap.value_or("(passed)"));
    lim.deviceLocalHeapBytes = device / 9 * 10;  // 90% of it is exactly the device total
    check(!checkUniformGpuPlan(plan, lim, {}, extra), "discrete device at 90% of the heap passes");
    lim.unified = true;
    lim.deviceLocalHeapBytes = 1;  // a unified device is not checked against its heap
    check(!checkUniformGpuPlan(plan, lim, {}, extra), "unified device skips the heap check");
    const auto uni = checkUniformGpuPlan(plan, lim, extra + device - 1, extra);
    check(uni && *uni == "the GPU path needs " + std::to_string(extra + device) +
                             " bytes of host memory beyond the CPU path; " +
                             std::to_string(extra + device - 1) + " bytes are left for this run",
          "unified: headroom = extra + device - 1 fires", uni.value_or("(passed)"));
    check(!checkUniformGpuPlan(plan, lim, extra + device, extra), "unified: headroom = extra + device passes");
    lim.unified = false;
    lim.deviceLocalHeapBytes = kMax;
    check(!checkUniformGpuPlan(plan, lim, extra + device - 1, extra),
          "discrete: the same headroom passes");
    check(contains(checkUniformGpuPlan(plan, lim, extra - 1, extra), "bytes of host memory beyond"),
          "discrete: headroom = extra - 1 fires");
    check(contains(checkUniformGpuPlan(plan, lim, std::uint64_t{0}, extra), "0 bytes are left for this run"),
          "headroom 0 fires");
    check(!checkUniformGpuPlan(plan, lim, std::nullopt, kMax), "no headroom: no host check");
  }

  // ---- text ------------------------------------------------------------------------------------
  check(formatGigabytes(1'587'108'864) == "1.6", "1,587,108,864 B is 1.6 GB");
  check(formatGigabytes(29'916'855'808ull) == "29.9", "the i9-10900K budget is 29.9 GB");
  check(formatGigabytes(0) == "0.0" && formatGigabytes(49'999'999) == "0.0" &&
            formatGigabytes(50'000'000) == "0.1",
        "rounding to one decimal");
  check(formatGigabytes(kMax) == "18446744073.7", "saturated bytes format");
  return cryo::testing::exitCode();
}
