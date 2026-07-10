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

## Revision 2026-07-05 — Lane C superseded: native application

Decision context: E1+E2 planning (`docs/PLAN-E1-native.md`) forced the Lane C question — Electron
shell + IPC sidecar vs. a standalone native program — and the user chose native. This section
supersedes Lane C above; Lanes A and B stand (Lane B is further demoted below).

**Decision: Lane C becomes a single native C++20 + Vulkan application, not a shell + sidecar.**
Compute (f64) and rendering share one Vulkan context, zero-copy — the solver's field buffers are the
rendering source, no IPC frame, no serialization boundary, no second process to keep alive. UI is
Dear ImGui (docking branch) + ImPlot for P-h/profile plots, windowed via GLFW. Stack is **all-MIT**:
Dear ImGui, ImPlot, GLFW (zlib, MIT-compatible), volk + Vulkan Memory Allocator (MIT), CoolProp
(MIT) — no LGPL/GPL anywhere in the native third_party tree (license-gate CI enforces this, matching
the existing npm-tree discipline).

**Electron was evaluated in depth and rejected.** The prior sidecar design (`docs/design/superseded-e2-native-program.md`
§3) weighed Electron against Tauri v2 and picked Electron on pinned-Chromium WebGPU determinism and
stack reuse (same TS/Vite/React surface, mature `child_process` stdio IPC for the sidecar). That
comparison was sound as far as it went, but it was answering the wrong question: it assumed the
truth-grade compute engine had to live behind a browser-rendering process at all. Put head-to-head
against a native app:
- **For Electron/shell+sidecar:** reuses the existing React/zustand/worker stack for the UI; pinned
  Chromium removes WebView2/Dawn drift as a variable; stdio frame IPC is well-understood.
- **For native:** zero-copy compute→render (no frame serialization, no second process, no IPC
  protocol to version and fuzz); no Chromium/V8/Node runtime tax (RSS, startup, installer size); no
  browser feature ceiling (WebGPU's f32-only compute, buffer-size negotiation, `navigator.gpu`
  worker-availability quirks) — Vulkan compute f64 runs directly against the vendor driver; one
  process, one crash domain, one profiler (RenderDoc/Nsight/RGP all attach directly).
- The user's call: native wins. The determinism and stack-reuse arguments for Electron are real but
  smaller than the cost of permanently capping the truth backend at what a browser sandbox will
  allow. Going native also collapses the "sidecar" IPC/versioning surface (frames.ts, protocolRev,
  supervisor/respawn logic) entirely — that whole design layer is unneeded, not just relocated.

**Dual-surface posture.** The web app is not retired — it remains the zero-install demo/reach
surface (no download, no install, works from a link on a client call). A branch `web-classic` is cut
from `main` immediately before the first `native/` commit: a lightweight, web-only snapshot that
seeds the eventual OSS drop of the 2D frontend (`docs/ARCHITECTURE-v2.md`'s licensing boundary
continues to apply on `main`). The native app is the pro/engineering surface: 3D workshop + CHT lab,
full engine ported to C++ with the TS implementation as golden reference.

**Cross-vendor Vulkan f64 required, HIP demoted.** The former plan (`docs/design/superseded-e2-native-program.md`
§D6, §4.4) was HIP-first (gfx1031 / RX 6800M) with Vulkan as a fallback. That is now inverted:
`shaderFloat64` is a **required Vulkan device feature** for the truth backend — cross-vendor
correctness (not just the reference AMD box) is a launch requirement. Deterministic threaded CPU-f64
is the universal fallback when a device lacks the feature or on driver failure. HIP is demoted to an
optional, indefinitely-deferred AMD-tuning lane — it may still be worth revisiting for RDNA-specific
throughput, but it is off the critical path and not gating anything.

**Lane B demoted to optional milestone W1.** WebGPU f32 browser preview — "drag the heat source,
watch it re-converge," entirely in-browser — is no longer a v2.x-in-sequence deliverable. It survives
as **W1**: an optional, droppable, demo-surface milestone in `docs/PLAN-E1-native.md`'s Track C,
undertaken only after the native Vulkan PCG core (N1) stabilizes, since W1 is explicitly a WGSL port
of that same kernel structure. Rationale for demotion: with the truth backend now native from day
one, the preview's original purpose (bridge the gap until a sidecar existed) is gone — it is now
purely a marketing/demo nicety on the web-classic surface, not a step on the path to engineering
numbers.

