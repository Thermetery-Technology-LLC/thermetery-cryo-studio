# GPU Acceleration Strategy — Web vs. Native (evaluated 2026-07-04)

Decision context: Cryo Studio's long-term differentiator is **conjugate heat transfer (CHT) simulation
of the evaporator/cold-plate region plus faithful suction/discharge line hydraulics** (user decision,
2026-07-04). Reference hardware: overclocked AMD RX 6800M — RDNA2 Navi 22, 40 CUs (~12–13 TFLOPS f32
at OC clocks), 12 GB GDDR6 on a 192-bit bus ≈ 384 GB/s, 96 MB Infinity Cache. Windows 11.

## The reframe: on Windows, web GPU *is* DirectX

Browsers do not use OpenGL on Windows. WebGL2 executes through ANGLE (GLSL → HLSL → **D3D11**);
WebGPU executes through Dawn (WGSL → HLSL → **D3D12**). "Web vs. DirectX" is really
"DirectX with a browser tax vs. DirectX raw". The GPU-side work runs at native speed either way —
the tax is elsewhere.

## The browser tax, itemized

| Dimension | Browser reality | Impact on Cryo Studio |
|---|---|---|
| CPU-side call overhead | validation + renderer↔GPU-process marshalling, ~10–25% | ~0 for our batched/instanced scenes |
| VRAM control | none in WebGL2 (browser evicts); WebGPU explicit but default limits 256 MB buffer / 128 MB storage binding — must request adapter limits; practical tab budget 2–4 GB | fine for v2; a ceiling for big transient CHT runs |
| Shader precision | f32 only (f16 optional); **no f64** | preview-grade solves OK; engineering-grade needs CPU or native |
| Profiling | no RGP/PIX attach, timer queries quantized | the genuinely messy part of web GPU work |
| Compute | WebGPU compute is real (1M+ elements at 60 fps demonstrated); WebGL2 has none | WebGPU is the in-browser compute path |
| Compatibility | one build, every OS, zero install; WebGPU ~82–85% desktop coverage with automatic WebGL2 fallback | demos/clients/OSU without installs — commercial reach |

Native (raw D3D12/Vulkan or a game engine) buys back the last ~20% CPU overhead, full 12 GB control,
f64, and real profilers — at the cost of abandoning the entire React/zustand/worker/CoolProp-WASM stack.

## Why CHT changes the answer (and how much)

The FDM/CHT solvers are **memory-bandwidth-bound** (conjugate gradient over sparse stencils).
Effective bandwidth: CPU worker ~10–30 GB/s; RX 6800M ~384 GB/s + Infinity Cache → **15–30×
per-iteration speedup is the realistic win**, before any algorithmic work. A 500k-cell CG iteration:
~10 ms CPU → well under 1 ms GPU. That is the difference between "run and wait" and "drag the heat
source, watch the field re-converge live."

f64 on RDNA2 runs at 1/16 rate (~0.8 TFLOPS) but stays bandwidth-bound for CG, so even native-f64
GPU beats CPU by ~5–10×. WebGPU cannot express f64 at all — hence the two-tier design below.

## Decision: three-lane strategy

1. **Lane A — browser (v2, unchanged):** WebGL-first rendering, `workshopRenderer: 'webgpu'` flag.
   Request elevated WebGPU adapter limits at init (`maxBufferSize`, `maxStorageBufferBindingSize`
   ≥ 1 GB where granted); `powerPreference: 'high-performance'` on every context (laptop dGPU vs
   iGPU selection). Spend VRAM freely: denser default field-probe grids (0.5 mm / ~2M cells is one
   instanced draw + an 8 MB DataTexture), 4× MSAA, multiple resident plate results for A/B overlays.
2. **Lane B — WebGPU f32 preview compute (v2.x):** the same voxel CHT solve compiled to WGSL for
   interactive preview; **the engineering number always comes from the validated f64 path**.
   Preview on GPU, truth on CPU/native — never blur that line in the UI (badge preview results).
3. **Lane C — desktop shell + native compute core (v3, the moat):** Electron/Tauri wrapper around
   the same web UI (pinned Chromium, our flags, filesystem access), plus a **native sidecar process**
   speaking the existing worker protocol over IPC: HIP (Navi 22 = gfx1031, supported by the Windows
   HIP SDK) or Vulkan compute, f64 where the physics demands it, full 12 GB, RGP-profilable.
   The browser build remains the demo/reach surface; the shell is the pro/engineering surface.

The architectural cost of keeping Lane C cheap is one seam, and we already have most of it: solvers
are pure modules behind a UI-agnostic worker protocol with typed-array I/O. v2 adds a
`SolverBackend` discriminator ('wasm-cpu' | 'webgpu-preview' | 'native-sidecar') to that protocol
so backends are swappable without UI changes.

## Explicitly rejected

- **Full native rewrite / game engine**: months of rework, loses the stack, gains headroom the
  rendering workload never uses. Rendering is not our bottleneck; physics is, and physics gets the
  sidecar instead.
- **WebGPU-only (no WebGL2 fallback)**: strands ~15% of desktop configs for zero feature gain in v2.
- **f64-in-browser workarounds** (double-double emulation in WGSL): 10–20× slowdown, kills the
  bandwidth advantage; the sidecar is the honest answer.
