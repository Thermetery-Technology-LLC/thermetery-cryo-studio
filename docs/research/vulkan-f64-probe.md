# Cryo Studio N0.1 — Vulkan f64 Compute Probe

**Machine:** Windows 11 IoT Enterprise LTSC 2024 (10.0.26100), AMD Radeon RX 6800M (RDNA2 / Navi 22, deviceID 0x73df)
**Date:** 2026-07-05
**Verdict:** GO — the Vulkan f64 compute lane is viable on this card. All four acceptance criteria pass.

---

## 1. Device info & shaderFloat64

| Property | Value |
|---|---|
| deviceName | AMD Radeon RX 6800M |
| deviceType | DISCRETE_GPU |
| apiVersion | 1.4.315 |
| driverVersion | 0x00800161 (2.0.353) |
| driverInfo | 25.8.1 (AMD proprietary shader compiler) |
| driverID | DRIVER_ID_AMD_PROPRIETARY |
| vendorID | 0x1002 (AMD) |
| deviceID | 0x73df (Navi 22) |
| shaderFloat64 | TRUE |
| shaderInt64 | TRUE |
| timestampPeriod | 10 ns/tick |
| conformanceVersion | 1.4.0.0 |

shaderFloat64 is exposed by vkGetPhysicalDeviceFeatures and was successfully ENABLED on the logical device (VkPhysicalDeviceFeatures.shaderFloat64 = VK_TRUE in vkCreateDevice). The probe both queries and USES f64 in real compute shaders, so this is a live confirmation, not just a capability flag.

The integrated Radeon 680M (GPU1, deviceID 0x1638) also reports shaderFloat64 = true, but the probe selects the discrete GPU (first DISCRETE_GPU found), which is the RX 6800M.

---

## 2. f64 compute correctness (N = 1,000,000)

Inputs are deterministic ramps: x[i] = 1.0 + (i%1000)*1e-3, y[i] = 0.5 + ((7i+3)%997)*1e-3. CPU reference computed in sequential f64.

| Test | max relative error | Threshold | Result |
|---|---|---|---|
| SAXPY y = a*x + y, a=2.5 | 2.220e-16 (1 ULP) | <=1e-12 | PASS |
| Dot product sum(x[i]*y[i]) | 7.468e-15 | <=1e-12 | PASS |

- CPU dot ref: 1496524.5313729888
- GPU dot:     1496524.531373... (bits 0x4136d5cc88080f99)

The dot ~7e-15 error is pure floating-point reordering (GPU tree/grid-stride summation order differs from the CPU sequential sum) — expected and far inside tolerance. The GPU arithmetic itself is IEEE-754 correct.

### Reduction pattern (prototypes the real solver deterministic reduction)

The dot product uses a fixed-shape, two-pass, workgroup-tree reduction with NO atomics — exactly the pattern the real CG solver will need:

- Pass 1 (mode=0): fixed grid of G = 1024 workgroups x 256 threads. Each thread grid-stride-accumulates x[i]*y[i] into a register over a fixed, ordered index subset, then the workgroup does a canonical binary-tree reduction in shared memory (for s = 128; s>0; s>>=1). Each workgroup writes exactly one partial -> 1024 partials.
- Pass 2 (mode=1): exactly 1 workgroup reduces the 1024 partials with the same tree shape -> single scalar.

The shape is data-independent (driven only by push constants n, mode), which is what makes it bit-reproducible.

---

## 3. Determinism

The dot product was run twice with identical inputs; the raw result bits were compared.

| Run | result bits |
|---|---|
| run 1 | 0x4136d5cc88080f99 |
| run 2 | 0x4136d5cc88080f99 |

PASS — byte-identical. Determinism also holds across separate process launches (report.json vs report_run2.json: same bits 0x4136d5cc88080f99). The fixed-shape tree reduction with no atomics gives fully reproducible f64 reductions on this driver — the property the solver depends on.

---

## 4. Bandwidth (sustained f64 SAXPY streaming)

Large SAXPY y = a*x + y on DEVICE_LOCAL memory. Working set = two 512 MB buffers = 1024 MB (>=256 MB requirement met). Traffic per element = read x + read y + write y = 24 bytes. Timed with GPU VK_QUERY_TYPE_TIMESTAMP queries (timestampPeriod = 10 ns/tick), first run excluded as warm-up.

| Run | Time | GB/s | Note |
|---|---|---|---|
| 0 | 10.37 ms | 155.3 | warm-up (excluded) |
| 1 | 5.75 ms | 280.2 | |
| 2 | 4.83 ms | 333.2 | |
| 3 | 4.83 ms | 333.4 | |
| 4 | 4.83 ms | 333.4 | best |
| 5 | 4.83 ms | 333.2 | |
| 6 | 4.84 ms | 332.5 | |
| 7 | 4.85 ms | 332.2 | |

Best sustained: 333.4 GB/s (reproduced at ~333.6 GB/s on a second process run). Target >=200 GB/s -> PASS. This is ~87% of the card ~384 GB/s theoretical peak — an excellent result for a simple streaming kernel. The warm-up run (155 GB/s) reflects first-touch/allocation effects and is correctly excluded.

---

## Go/No-Go verdict for the Vulkan f64 lane

### GO — Vulkan f64 compute lane is viable.

| Criterion | Result |
|---|---|
| shaderFloat64 exposed & usable | yes |
| f64 correctness <=1e-12 rel (saxpy & dot) | 2.2e-16 / 7.5e-15 |
| Deterministic reduction (byte-identical, no atomics) | yes, incl. cross-process |
| Bandwidth >=200 GB/s | 333 GB/s (87% of peak) |

The card supports the full f64 CG kernel plan (N1.3): native double arithmetic is IEEE-correct, the fixed-shape no-atomics tree reduction is bit-reproducible, and memory bandwidth has comfortable headroom for a bandwidth-bound iterative solver.

---

## Driver quirks / notes observed

- timestampPeriod = 10 ns on the AMD proprietary driver (compute-queue timestamp clock ticks every 10 ns). Coarse but fine for millisecond-scale kernels. The compute queue reports non-zero timestampValidBits, so timestamp queries on the compute queue are valid.
- vulkaninfo emits a benign warning: "windows_read_data_files_in_registry: Registry lookup failed to get layer manifest files" and complains that overlay layers (VK_LAYER_AMD_switchable_graphics, VK_LAYER_OBS_HOOK, VK_LAYER_RTSS) advertise API 1.3 < the app requested 1.4. These are OBS/RivaTuner/Steam overlay layers hooking globally; they do NOT affect headless compute. The probe requests apiVersion 1.2 and enables no layers, so it is unaffected.
- No Vulkan validation layers are installed (no SDK). The probe ran without validation; given it uses a narrow, well-trodden compute path (storage buffers, push constants, timestamps) and produces bit-correct results, this is acceptable for a capability probe. For deeper debugging of the real solver later, install the SDK VK_LAYER_KHRONOS_validation.
- f64 reduction reordering produces ~7e-15 divergence from a naive sequential CPU sum. This is not error — it is summation order. The GPU result is internally deterministic; if the CG solver ever needs GPU==CPU bit-match, the CPU reference must use the same tree order (or comparison stays tolerance-based, as here).
- Toolchain had to be bootstrapped from scratch (see below) — no Vulkan SDK, no compiler, no winget were present. Only the AMD driver Vulkan ICD (vulkan-1.dll + vulkaninfo) existed.

---

## Environment / toolchain bootstrap

Nothing pre-installed except the AMD Adrenalin driver Vulkan runtime. Probed and found ABSENT: Vulkan SDK, glslangValidator, cl/MSVC, clang, gcc, winget, vswhere. Present: C:\Windows\System32\vulkaninfo.exe, C:\Windows\System32\vulkan-1.dll (the loader).

Rather than the GUI Vulkan SDK installer, a minimal self-contained toolchain was assembled from GitHub (the only reliably-reachable host; the LunarG API intermittently failed on this flaky network):

| Component | Source | Purpose |
|---|---|---|
| w64devkit v2.8.0 (g++ 16.1.0) | github.com/skeeto/w64devkit | C++ compiler (self-contained, no MSVC needed) |
| glslang (16.3.0, main-tot) | github.com/KhronosGroup/glslang releases | glslangValidator (GLSL->SPIR-V) |
| Vulkan-Headers (main) | github.com/KhronosGroup/Vulkan-Headers | vulkan/vulkan.h |

No import library was needed: the probe uses VK_NO_PROTOTYPES and loads vulkan-1.dll dynamically via LoadLibrary/vkGetInstanceProcAddr. This sidesteps needing vulkan-1.lib from the SDK entirely.

All downloads were wrapped in a 5-attempt retry loop (dl.ps1). Every download succeeded on the first attempt despite the flaky-network warning.

---

## Files in this deliverable

| File | What |
|---|---|
| probe.cpp | Host program (raw Vulkan, dynamic loader) |
| saxpy.comp / saxpy.spv | f64 SAXPY kernel (GLSL / compiled SPIR-V) |
| dot_reduce.comp / dot_reduce.spv | f64 fixed-shape two-pass tree-reduction kernel |
| build.sh | Build script (compiles shaders + host) |
| dl.ps1 | Retry-loop downloader used for bootstrap |
| probe.exe | Compiled probe |
| report.json / report_run2.json | Machine-readable results (two runs) |
| REPORT.md | This file |
| tools/ | Bootstrapped toolchain (w64devkit, glslang, Vulkan-Headers) |

---

## Exact reproduction commands

From vulkan-probe/ (Git Bash):

    # 1. Rebuild shaders + host (toolchain already in ./tools)
    bash build.sh

    # 2. Run the probe (writes report.json)
    ./probe.exe report.json

build.sh prepends tools/w64devkit/bin to PATH (required so g++ finds as/ld), includes tools/vkheaders/Vulkan-Headers-main/include, and needs NO link libraries (dynamic vulkan-1.dll load).

To re-bootstrap the toolchain on a clean machine (PowerShell), download+extract:
- w64devkit: github.com/skeeto/w64devkit/releases/download/v2.8.0/w64devkit-x64-2.8.0.7z.exe  -> run "w64devkit.7z.exe -y -o<tools>" (silent self-extract)
- glslang:   github.com/KhronosGroup/glslang/releases/download/main-tot/glslang-master-windows-Release.zip -> Expand-Archive
- headers:   github.com/KhronosGroup/Vulkan-Headers/archive/refs/heads/main.zip -> Expand-Archive

Device-info-only check (no build needed):
    vulkaninfo | grep -i shaderFloat64      # -> shaderFloat64 = true
