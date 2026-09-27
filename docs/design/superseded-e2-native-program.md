> **Provenance.** Authored 2026-07-05 by the E1/E2 design panel (panel seat 2 of 3; verified against
> code at `C:\Users\Administrator\cryobench` 2026-07-05: `protocol.ts`/`client.ts`/`engine.worker.ts`,
> `fdm.ts`, `plate/index.ts`, `vite.config.ts`, `check-bundle.mjs`, `workshop/renderer.ts`, `types.ts`).
> Status: **adopted with a superseding architecture decision.** This document's Electron desktop
> shell + native C++ sidecar (§3, §D5, §D6, milestones "Lane C") is **SUPERSEDED by the native-app
> decision** recorded in `docs/PLAN-E1-native.md` (user decision, 2026-07-05): E2's truth backend
> ships as a **single native C++20 + Vulkan application** (compute f64 *and* rendering, zero-copy,
> Dear ImGui docking, all-MIT stack) — there is no Electron shell, no stdio sidecar process, no
> renderer/main-process split. The former "sidecar" design below is promoted wholesale: its compute
> core, frame/design-file model, CPU-f64 floor, and parity-golden machinery become the native
> application's core, running in-process instead of over an IPC frame protocol. Cross-vendor Vulkan
> f64 (`shaderFloat64` required device feature) replaces the HIP-first GPU plan; HIP is demoted to an
> optional, indefinitely-deferred AMD-tuning lane. WebGPU f32 preview (Lane B below) survives, demoted
> to an optional demo-surface milestone (W1) — see `docs/research/gpu-strategy.md`'s
> "Revision 2026-07-05" section and `docs/PLAN-E1-native.md` for the full rationale and the current
> milestone list. The distributed-line-segment design (§2.2, §4.6, "Lane S") is unaffected by the
> shell/sidecar supersession and remains adopted as originally written. Original text is kept intact
> below as the engineering record — the frame protocol, contracts, and numerics it describes are
> still the reference for the native port's design, just without the process boundary.
>
> **Amendment 2 (2026-07-05) — outer-loop scheme SUPERSEDED.** §4.5's coupled-CHT outer loop
> ("Anderson(m=3) … 2 Picard warmup ω=0.5 … tolWallK 1e-3 … cap 50") and §2.4's
> `ChtSteadyInput.outer { andersonDepth, tolWallK: 1e-3, maxIterations: 50, relax: 0.5 }` are
> superseded by the SHIPPED TS scheme (`src/engine/plate/channels/couple.ts`, e1-0.1.0;
> PLAN-E1-native Amendments 1–2): damped Picard on the wall-temperature field, `\omega=1` full steps
> with lagged-E/S freeze, growth safeguard 0.25 after 2 consecutive residual increases, duty
> under-relax `\omega=0.5`, gates `\|G(w) - w\|_\infty < 0.05\text{ K}` AND duty totals < 1%, cap min(30, max(2,
> spec ?? 12)). Anderson(3) was implemented in TS and REJECTED (duty-state mutation defeats
> secant extrapolation); `andersonDepth` is retired to an off-by-default experimental flag and
> §4.5's "Anderson ≤ 8 iterations" test is no longer a gate anywhere. Likewise §4.5's flow
> split ("damped Newton on ln ṁ, equal-split start, tol 1e-4") is superseded by shipped
> `flowSplit.ts` (secant-to-common-ΔP, damping 0.7, ±50% clamp, floor 2%/N, spread 1e-3,
> warm-start branch continuation), and §2.4's `ChannelStation` shape by the shipped
> `ChannelBins` (`geodesic.ts`).

---

# E2 Design — GPU CHT Moat + Platform (WebGPU f32 preview, desktop shell, native f64 sidecar, distributed lines)

Verified against code 2026-07-05: `protocol.ts`/`client.ts`/`engine.worker.ts` (no backend field, id-correlated pending map, dead-worker replace), `fdm.ts` (Jacobi-PCG, active renumbering, `nbTable` n×6, `diag = G \cdot deg + \Sigma hA`, tol 1e-6), `plate/index.ts` (uniform hCoolant/Tcoolant — per-class scalar BCs, which materially simplifies the GPU assembly, see §4.2), `vite.config.ts` (function-form manualChunks, `three-webgpu` lazy split), `check-bundle.mjs` (marker scan), `workshop/renderer.ts` (adapter-limit request pattern to reuse), `types.ts` (LineSpec/LoopLines as planned). Digest confirmed accurate.

---

## 1. Design decisions with rationale

**D1 — `SolverBackend` is a per-request field, not client state.** One session legitimately mixes backends (f32 preview streaming while an f64 truth run executes). A client-level mode would serialize that and make "the engineering number always from f64" a UI convention instead of a structural fact. Every result carries a `SolveProvenance` echo of what actually ran.

**D2 — Badge discipline is enforced by *grade*, not backend.** `grade: 'preview' | 'engineering'` is derived (f32 ⇒ preview, f64 ⇒ engineering) and the appStore has two separate slots: `plate.result` accepts only `grade === 'engineering'` (setter-validated), `plate.previewField` is an ephemeral f32 field that only drives 3D painting under an always-visible "PREVIEW · f32" chip. Preview can never leak into the results panel, exports, or Rjc readouts by construction.

**D3 — WebGPU device lives in the engine worker** (`navigator.gpu` is available in dedicated workers on Chromium, our only guaranteed WebGPU target; the shell pins Chromium). Keeps one protocol surface, keeps the main thread free for R3F, and the T field is already worker-side for expansion/postprocessing. If worker-side `navigator.gpu` is absent (Firefox/Safari), `webgpu-preview` reports unavailable and preview falls back to solve-on-drag-end via `wasm-cpu` — no attempt at "CPU live streaming."

**D4 — GPU algorithm: Jacobi-PCG with deterministic workgroup-tree reductions**, not Chebyshev, not red-black SOR. Chebyshev needs a `\lambda_{min}` estimate (grid- and BC-dependent for these void-riddled domains; a bad estimate silently wrecks convergence, and estimating it needs a Lanczos pass — complexity for nothing). SOR needs an ω guess and converges as `O(\kappa)` vs PCG's `O(\sqrt{\kappa})`. PCG is the *same algorithm as the CPU/f64 paths*, which makes parity testing iterate-comparable and makes the WGSL kernels a direct prototype for the later HIP f64 kernels. f32 accumulation: tree reduction error `\approx \log_2(n) \cdot \varepsilon \approx 20 \cdot 6e-8 \approx 1.2e-6` relative at 600k cells — negligible against the 1e-4 preview tolerance; loss-of-orthogonality stagnation is handled by periodic true-residual recomputation and a stagnation detector (§4.3).

**D5 — Desktop shell: Electron** (full comparison in §3 below). The dispositive criterion is pinned-Chromium determinism for WebGPU: Tauri v2 on Windows rides evergreen WebView2, whose Dawn version, flags, and adapter behavior drift under our users' feet — directly hostile to "determinism is a product feature." Fixed-Version WebView2 erases Tauri's size advantage. Electron also gives `app.commandLine.appendSwitch` control over Dawn/adapter flags and mature Node `child_process` stdio streaming for the sidecar.

**D6 — Sidecar: portable C++ core, CPU-f64 backend first, HIP f64 backend second, Vulkan-f64 as the fallback lane.** The CPU-f64 native core (OpenMP + deterministic reductions) validates the entire IPC/parity/supervisor machinery with zero GPU risk and already beats WASM ~2–4× (threads + AVX2). gfx1031's official Windows HIP SDK status is uncertain — resolved by an early probe milestone (C0) on the real box, with the Vulkan `shaderFloat64` path (supported by AMD's Windows driver on RDNA2) as plan B. CoolProp never crosses into the sidecar: the TS worker precomputes `FluidTables` (fixed 256-point log-spaced saturation grid) and ships them in the request — sidecar stays pure-numeric and deterministic.

**D7 — IPC: length-prefixed binary frames over stdio** (JSON header + raw typed-array payload sections). Not WebSocket: no port allocation, no Windows Firewall prompts, lifecycle tied to the parent pipe, and Electron main already owns the child. Windows pipes do >1 GB/s; a 600k-cell f64 field is 4.8 MB.

**D8 — Segments are authoritative when present; aggregates stay as denormalized summary.** `LineSpec.segments?` is strictly additive; absent ⇒ M1 lumped path byte-identical. Segment counts derive from route geometry legs (fixed, never adaptive) so determinism holds. The march is a single fixed forward sweep inside pass 2 of the existing two-pass mdot/ΔP structure — no new inner loops, FD-Jacobian smoothness preserved.

**D9 — Lane B before Lane C.** Justification in §7.

**D10 — Determinism scope, stated honestly:** byte-identical rerun on the same machine/device/driver for every backend (fixed iteration chunking, fixed reduction trees, no atomics in reductions, static thread partitioning). Cross-*device* bitwise identity is NOT promised for GPU paths (FMA contraction and wavefront width differ); cross-backend agreement is a toleranced parity gate, not an identity.

---

## 2. Exact TS contracts (new/revised — all contract-file edits are [F])

### 2.1 `src/engine/worker/protocol.ts` (rev 2)

```ts
export type SolverBackend = 'wasm-cpu' | 'webgpu-preview' | 'native-sidecar';
export type ResultGrade = 'preview' | 'engineering';

/** Echo of what actually executed. Attached to every solver result. */
export interface SolveProvenance {
  backend: SolverBackend;
  precision: 'f32' | 'f64';
  /** Derived invariant: f32 ⇒ 'preview', f64 ⇒ 'engineering'. */
  grade: ResultGrade;
  /** Display-only device string, e.g. 'AMD Radeon RX 6800M'. Never used in numerics. */
  device?: string;
}

export interface BackendCapabilities {
  webgpu: {
    available: boolean;
    device?: string;                       // adapter.info description
    maxStorageBufferBindingSize?: number;  // granted, bytes
  };
  /** Filled by the shell bridge, always {available:false} in the browser build. */
  sidecar: {
    available: boolean;
    version?: string;
    protocolRev?: number;
    backends?: Array<{ kind: 'cpu-f64' | 'hip-f64' | 'vulkan-f64'; device?: string }>;
  };
}

/** Mutable BC/load fields of a preview session. Geometry (mesh/voxelSize/wettedMode)
 *  is immutable per session — changing it means previewStop + previewStart. */
export interface PlatePreviewPatch {
  sources?: HeatSourceRect[];
  hCoolant?: number;
  Tcoolant?: number;
  hAmbient?: number | null;   // null clears the ambient BC
  Tambient?: number | null;
}

export type WorkerRequest =
  | { id: number; kind: 'init' }
  | { id: number; kind: 'runCycle'; spec: SystemSpec }
  /** backend absent ⇒ 'wasm-cpu' (v2-compatible). Worker rejects a backend it
   *  cannot execute with kind:'error' — the client resolves availability first. */
  | { id: number; kind: 'runPlate'; input: PlateSimInput; backend?: SolverBackend }
  | { id: number; kind: 'dome'; fluid: string }
  | { id: number; kind: 'previewStart'; input: PlateSimInput }   // id becomes sessionId
  | { id: number; kind: 'previewPatch'; sessionId: number; patch: PlatePreviewPatch }
  | { id: number; kind: 'previewStop'; sessionId: number };

export type WorkerResponse =
  | { id: number; kind: 'ready'; fluids: FluidInfo[]; capabilities: BackendCapabilities }
  | { id: number; kind: 'cycleResult'; result: SystemResult }
  | { id: number; kind: 'plateResult'; result: PlateSimResult }
  | { id: number; kind: 'domeResult'; dome: SaturationDome }
  | { id: number; kind: 'progress'; pct: number | null; note: string }
  /** Streamed field for a live preview session. T is full-grid (NaN voids),
   *  transferable. Non-terminal; many per session. */
  | { id: number; kind: 'previewField'; sessionId: number; T: Float32Array;
      iteration: number; relResidual: number; converged: boolean;
      provenance: SolveProvenance }
  | { id: number; kind: 'previewEnded'; sessionId: number;
      reason: 'stopped' | 'error' | 'deviceLost'; message?: string }
  | { id: number; kind: 'error'; message: string };

export interface EngineClient {
  ready(): Promise<{ fluids: FluidInfo[]; capabilities: BackendCapabilities }>;
  runCycle(spec: SystemSpec): Promise<SystemResult>;
  runPlate(input: PlateSimInput, onProgress?: (pct: number | null, note: string) => void,
           backend?: SolverBackend): Promise<PlateSimResult>;
  dome(fluid: string): Promise<SaturationDome>;
  /** Returns a live session handle; onField fires per streamed chunk. */
  startPreview(input: PlateSimInput,
               onField: (f: { T: Float32Array; iteration: number;
                              relResidual: number; converged: boolean }) => void,
               onEnded: (reason: string, message?: string) => void): PreviewSession;
}
export interface PreviewSession {
  patch(p: PlatePreviewPatch): void;   // coalesced worker-side; latest wins
  stop(): void;
}
```

`PlateSimResult` (types.ts) gains one optional field: `provenance?: SolveProvenance` (absent ⇒ legacy wasm-cpu f64 engineering).

### 2.2 `src/engine/types.ts` — distributed line segments

```ts
/** One physical leg of a routed line. Strict SI. */
export interface LineSegment {
  length: number;          // m, developed (straight + its terminating fillet arc)
  /** m; absent ⇒ parent LineSpec.innerDiameter. */
  innerDiameter?: number;
  /** Bend angle terminating this segment, rad. 0/absent = straight junction. */
  bendAngle?: number;
  /** Ambient heat gain applied to THIS segment, W. Default 0. */
  heatGain?: number;
  /** Elevation change over this segment, m (+up). Reserved: static head, E2.x. */
  elevation?: number;
}

export interface LineSpec {
  // ...existing fields unchanged (length, innerDiameter, bendCount,
  //    totalBendAngle?, heatGain?) — REMAIN the authoritative model when
  //    segments is absent (M1 lumped path, byte-identical).
  /**
   * Distributed representation (E2). When present it is AUTHORITATIVE and the
   * aggregate fields above are a denormalized summary the router keeps in sync:
   * Σ length ≈ length, Σ bendAngle ≈ totalBendAngle, Σ heatGain ≈ heatGain
   * (loader drops segments on >0.1% mismatch with SEGMENTS_AGGREGATE_MISMATCH).
   * Fixed count derived from route geometry — never adaptive. Max 64.
   */
  segments?: LineSegment[];
}

export interface ChargeItem {
  // ...existing unchanged...
  /** Per-segment breakdown, present iff the line had segments. */
  perSegment?: Array<{ index: number; volume: number; meanDensity: number; mass: number }>;
}

export interface LineDrops {
  // ...existing four totals unchanged (totals now = Σ segment drops)...
  /** Per-segment cumulative states, present iff segments were marched. */
  profiles?: Partial<Record<'suction' | 'discharge' | 'liquid' | 'twoPhase',
    Array<{ P: number; h: number; T: number; x: number | null }>>>; // state AFTER each segment
}
```

### 2.3 Sidecar frame protocol (`src/engine/sidecar/frames.ts`, mirrored in C++)

Wire format per frame: `u32 magic 0x4352594F ('CRYO') | u32 headerByteLen | headerJSON(utf8) | payload…`, little-endian, payload sections 8-byte aligned.

```ts
export const SIDECAR_PROTOCOL_REV = 1;

export interface FrameHeader {
  id: number;
  kind: string;                       // request/response kind
  json?: unknown;                     // structured (non-array) body
  payload?: Array<{ name: string; dtype: 'f64' | 'f32' | 'i32' | 'u32' | 'u8';
                    byteLength: number }>;
}
// Requests:  hello | ping | runPlate | runCht | cancel
// Responses: helloAck{version, protocolRev, backends} | pong | progress
//          | plateResult | chtResult | chtFrame (streamed, non-terminal)
//          | cancelled | error
```

### 2.4 CHT contracts (`src/engine/cht/types.ts` — closed-side; consumes E1's channel extraction)

```ts
/** Fixed-grid saturation-line property tables (computed worker-side from CoolProp,
 *  256 log-spaced pressures spanning [0.5·Pmin_expected, 2·Pmax_expected]).
 *  The ONLY property source inside the sidecar — determinism + no CoolProp in C++. */
export interface FluidTables {
  fluid: string;
  P: Float64Array;      // 256, Pa, log-spaced, ascending
  Tsat: Float64Array; rhoF: Float64Array; rhoG: Float64Array;
  hF: Float64Array; hG: Float64Array; muF: Float64Array; muG: Float64Array;
  kF: Float64Array; cpF: Float64Array; sigma: Float64Array;
  /** Superheated-vapor grid for exit-superheat states: h(P,T) on P(16)×T(32). */
  vapor: { P: Float64Array; T: Float64Array; h: Float64Array; rho: Float64Array };
}

export interface ChannelStation { s: number; Dh: number; area: number; perimeter: number; }
export interface ChannelGeometry {           // produced by E1's extraction
  id: number;
  stations: ChannelStation[];                // fixed count from geometry
  faceCells: Int32Array;                     // wetted Robin faces owned by this channel
  faceStation: Int32Array;                   // parallel: station index per face
}

export interface ChtSteadyInput {
  grid: VoxelGridInfo; solid: Uint8Array; k: number;
  channels: ChannelGeometry[];
  inlet: { P: number; h: number; mdotTotal: number };  // from cycle state 4
  loads: Array<{ cell: number; Q: number }>;
  ambient?: { h: number; T: number; cells: Int32Array };
  tables: FluidTables;
  outer: { maxIterations: number;            // default 50 (hard deterministic cap)
           tolWallK: number;                 // default 1e-3 K
           andersonDepth: number;            // default 3
           relax: number };                  // default 0.5 (Picard fallback)
}

export interface ChtChannelResult {
  id: number;
  mdot: number; dP: number; exitSuperheat: number;
  profile: { s: Float64Array; P: Float64Array; x: Float64Array;
             h2p: Float64Array; Twall: Float64Array };   // h2p = local boiling coeff
  dryoutRisk: boolean;
}
export interface ChtSteadyResult {
  ok: boolean; T: Float64Array; channels: ChtChannelResult[];
  outerIterations: number; wallDeltaK: number;
  energyClosure: { Qin: number; Qout: number; relError: number };
  provenance: SolveProvenance; warnings: SimWarning[]; error?: string;
}

export interface ChtTransientInput extends ChtSteadyInput {
  material: { rho: number; cp: number };
  /** FIXED schedule (determinism): explicit array of dt, e.g. geometric ramp. */
  dtSchedule: Float64Array;
  T0: number;                                 // uniform initial plate temperature
  loadEvents?: Array<{ step: number; loads: Array<{ cell: number; Q: number }> }>;
}
```

### 2.5 `src/store/appStore.ts` additions

```ts
export interface BackendPrefs {
  /** Live preview: 'auto' = webgpu if capable else off (drag-end CPU solve). */
  preview: 'auto' | 'webgpu-preview' | 'off';
  /** Truth runs: 'auto' = native-sidecar if connected else wasm-cpu. */
  truth: 'auto' | 'native-sidecar' | 'wasm-cpu';
}
// state: backendPrefs, backendCaps (from ready()), sidecarStatus:
//   'absent' | 'connecting' | 'connected' | 'restarting' | 'incompatible'
// plate slice: previewField: { T: Float32Array; converged: boolean;
//   iteration: number } | null   — NEVER feeds plate.result;
// setPlateResult(r) asserts r.provenance?.grade !== 'preview'.
```

### 2.6 Shell preload bridge (`shell/src/preload.ts` — the only renderer↔shell API)

```ts
export interface CryoShellBridge {
  version: string;
  openStlDialog(): Promise<{ name: string; bytes: ArrayBuffer } | null>;
  saveFileDialog(suggested: string, bytes: ArrayBuffer): Promise<boolean>;
  sidecar: {
    status(): Promise<BackendCapabilities['sidecar'] & { state: string }>;
    /** Sends one encoded frame; resolves with the terminal response frame.
     *  Streamed non-terminal frames arrive via onFrame. */
    request(frame: ArrayBuffer): Promise<ArrayBuffer>;
    onFrame(cb: (frame: ArrayBuffer) => void): () => void;
    restart(): Promise<void>;
  };
}
// window.cryoShell?: CryoShellBridge   (absent in browser build)
```

---

## 3. Desktop shell decision — Electron vs Tauri v2

> **SUPERSEDED (2026-07-05).** This entire section (and D5/D6 above) is replaced by the native-app
> decision: no Electron, no Tauri, no shell process at all. See the provenance header at the top of
> this file and `docs/PLAN-E1-native.md`.

| Criterion | Electron | Tauri v2 (Windows) | Weight for Cryo Studio |
|---|---|---|---|
| WebGPU determinism | Chromium pinned per app version; Dawn version frozen; identical on every install | Evergreen WebView2 — Dawn/flags/adapter policy drift with monthly Edge updates; Fixed-Version runtime exists but is ~500 MB, manually serviced, kills the size win | **Dispositive.** Determinism is a product feature; the preview solver's behavior must not change under users' feet |
| Flag/limit control | `app.commandLine.appendSwitch` (Dawn features, adapter selection, `force_high_performance_gpu`) | Limited passthrough via WebView2 additional-args; not all honored, version-dependent | High — we run elevated limits + hybrid-GPU selection |
| Sidecar spawn/lifecycle | Node `child_process` stdio streams, mature backpressure | Built-in sidecar bundling (convenient), Rust process API | Tie; Electron stdio streaming is exactly what D7 needs |
| Filesystem (STL/STEP) | `dialog` + `fs`, trivial | Plugins, fine | Tie |
| Installer size | ~90–120 MB | ~15 MB (evergreen) / ~large (fixed WebView2) | Tauri wins only if we accept evergreen — which we don't |
| Update story | electron-builder + autoUpdater (NSIS), mature | Tauri updater, fine | Tie |
| Dev ergonomics | TS everywhere, electron-vite, same Vite dev server | Requires a Rust shell layer (team writes TS + C++ already; adding Rust is a third toolchain) | Electron |

**Recommendation: Electron**, packaged with electron-builder (NSIS, Windows x64 first), sidecar as `extraResources`. Renderer = the existing Vite build unchanged; `contextIsolation: on`, `nodeIntegration: off`, no remote content, CSP locked; preload exposes only `CryoShellBridge`. The browser build remains the demo/reach surface — the shell adds `window.cryoShell` and nothing else changes in app code (capability discovery does the rest).

---

## 4. Algorithms — real numerics

### 4.1 Backend resolution & dispatch flow

- `ready()` gains capability probing: worker tries `navigator.gpu?.requestAdapter({powerPreference:'high-performance'})` (reusing the limit-clamping pattern from `workshop/renderer.ts`), reports `capabilities.webgpu`. Main-thread client asks `window.cryoShell?.sidecar.status()` and merges `capabilities.sidecar`.
- A thin `resolveBackend(role: 'preview'|'truth', prefs, caps)` pure function (unit-testable) maps prefs+caps → concrete backend. The client never sends a backend the worker/sidecar can't run; if capabilities change mid-flight (device lost, sidecar crash), in-flight requests reject and the UI status chip flips — mirroring the existing dead-worker pattern.
- `native-sidecar` requests bypass the web worker entirely: `SidecarEngineClient` (renderer-side) encodes protocol-equivalent frames and routes them through the preload bridge; the property tables are still computed in the web worker (CoolProp lives there) via a new internal `tables` request, then attached to the sidecar frame.

### 4.2 WebGPU f32 preview solver (`src/engine/gpu/`)

**Host-side precompute (CPU, per geometry — a "plate session"):** run the existing voxelize → classifyVoids → collectBoundaryFaces → active renumbering exactly as today; additionally build per-active-cell `wettedCount: Uint8Array(n)` and `ambientCount: Uint8Array(n)`. Because `PlateSimInput` has *uniform* hCoolant/Tcoolant and hAmbient/Tambient (verified in `plate/index.ts`), the Robin accumulation collapses to counts: `\Sigma hA(cell) = dx^2 \cdot (hC \cdot wc + hA \cdot ac)`, `\Sigma hAT(cell) = dx^2 \cdot (hC \cdot TC \cdot wc + hA \cdot TA \cdot ac)`. This makes BC re-assembly on patch a pure-GPU operation with a 32-byte uniform update — no per-drag 5 MB uploads.

**Buffers (all `storage`, `n = \text{active cells} \leq 600k`):**
- Static per session: `nbTable: i32[6n]` (24n B), `diagBase: f32[n]` (`= G \cdot deg`), `wettedCount+ambientCount: u32 packed [n]`, `bNorm` scratch.
- Updated per patch: `q_src: f32[n]` (per-cell Neumann W — CPU rasterizes rects over loaded columns, only ~`10^3` nonzero, uploaded as a compact (index,value) list applied by a tiny kernel), uniforms `{ G, area, hC, TC, hA, TA, n }`.
- Solver state: `x, r, z, p, q, diag, b: f32[n]`; `partials: f32[ceil(n/512)]`; `scalars: f32[8]` (rz, rzNew, pq, rr, alpha, beta). Total ≈ 64n B ≈ 38 MB at 600k — trivial for the granted ≥1 GiB limits.

**WGSL kernel inventory (workgroup size 256, one dispatch dimension):**
1. `assemble` — `diag[i] = diagBase[i] + area \cdot (hC \cdot wc + hA \cdot ac)`; `b[i] = area \cdot (hC \cdot TC \cdot wc + hA \cdot TA \cdot ac) + q_src[i]`.
2. `stencil` — `q = A \cdot p`: `q[i] = diag[i] \cdot p[i] - G \cdot \Sigma p[nb]` over the ≤6 entries of `nbTable`.
3. `dot_pass1` — fused variants: (a) `p \cdot q \to partials`; (b) `z = r/diag` fused with `r \cdot z \to partials` and `r \cdot r \to partials2`. Each workgroup reduces 512 elements via sequential-addressing shared-memory tree (fixed order ⇒ deterministic).
4. `dot_pass2` — one workgroup tree-reduces `partials` (≤1172 entries at 600k) into `scalars[k]`.
5. `alpha_beta` — single-thread kernels: `alpha = rz/pq`; `beta = rzNew/rz; rz = rzNew`.
6. `update_xr` — `x += alpha \cdot p; r -= alpha \cdot q`. `update_p` — `p = z + beta \cdot p`.
7. `true_residual` — `r = b - A \cdot x` (drift correction).
8. `init` — `x = x0` (conductance-weighted mean Tf, computed CPU-side as today), then `true_residual`.

No atomics anywhere; α/β never leave the GPU (no per-iteration readback stall).

**Iteration structure (deterministic chunking):** encode K = 25 iterations per command buffer; after submit, `mapAsync` a 4-byte staging copy of `rr` and test `\sqrt{rr}/\|b\| \leq 1e-4` **only at chunk boundaries** — so the iterate sequence is a pure function of the input, independent of wall clock. Every 8 chunks (200 iterations) prepend `true_residual`. Cap: 3000 iterations. Stagnation guard: if relRes improves < 1% over 8 consecutive chunks, stop, mark `converged: false`, still emit the field (preview paints, badge says "not fully converged"). Expected: at 600k cells the stencil is ~15 MB traffic/iter ⇒ ~0.05–0.1 ms/iter on the 6800M; typical converge 400–900 iterations ≈ 0.05–0.15 s — genuinely interactive.

**Streaming:** after any chunk, if ≥ 50 ms since last emit (and always on convergence/stop), copy `x` → staging → map → expand to full-grid `Float32Array` (NaN voids) → `previewField` with transfer. Emission cadence is wall-clock (allowed: it never affects the math).

**Patch semantics:** `previewPatch` messages coalesce worker-side (latest wins per field); a patch triggers `assemble` + `init` + restart of the chunk loop, warm-started from the previous `x` (deterministic: warm start value is the previous *converged or last-emitted-chunk* iterate — define it as "state at last completed chunk," which is machine-deterministic).

**One-shot `runPlate` with `backend:'webgpu-preview'`** reuses the same machinery without streaming and returns a `PlateSimResult` with `provenance {backend:'webgpu-preview', precision:'f32', grade:'preview'}` — used by tests and by A/B display, never accepted into `plate.result`.

**Bundle discipline:** `src/engine/gpu/**` imports nothing from three (raw WebGPU API; WGSL as template-literal consts in `kernels.ts`). The worker lazy-imports it on first preview/gpu request (`await import('./gpu')`) so it lands in its own worker chunk. `check-bundle.mjs` gains: (a) eager worker chunk must not contain `'workgroup_size'`/`'@compute'` markers; (b) gpu chunk budget < 60 kB (it is only our code); (c) existing three-chunk WebGPU-marker gate unchanged.

### 4.3 f32 error posture (why this is safe at preview grade)

Reductions: pairwise/tree ⇒ error ~ `\log_2(n) \cdot \varepsilon \approx 1e-6` relative — irrelevant. The real f32 risks are (i) stagnation of recursively-updated residual around relRes ~ `\sqrt{\varepsilon} \approx 3e-4` — countered by true-residual recomputation every 200 iterations, which restores attainable accuracy to ~1e-5; (ii) κ growth on extreme h contrast (thin fins + huge h): countered by the stagnation stop. At relRes 1e-4 on these Jacobi-preconditioned SPD systems the field error is empirically ~1e-3–1e-2 of the temperature *rise*; acceptance thresholds in §5 are set accordingly (1% of rise), with the CI SwiftShader tests at small n proving exactness of the implementation (not the precision).

### 4.4 Native sidecar f64 conduction (HIP)

> **SUPERSEDED (2026-07-05).** HIP is demoted to an optional, indefinitely-deferred AMD-tuning lane.
> The required cross-vendor truth-backend path is Vulkan compute f64 (`shaderFloat64` required
> device feature) inside the native application, with deterministic threaded CPU-f64 as the
> universal fallback. Text below is retained as the engineering record of the HIP-first design.

Same PCG structure as §4.2 transliterated to HIP f64: `__global__` stencil/axpy kernels, dot products via two-stage tree reduction with **fixed block size 256 and fixed grid mapping** (no `atomicAdd` — determinism), scalars resident on device, chunked convergence checks (K = 50, tol 1e-8 — tighter than WASM's 1e-6 because the outer CHT loop needs a smooth inner map). f64 on RDNA2 is 1/16 rate but CG is bandwidth-bound: stencil traffic ~30 MB/iter at f64 ⇒ ~0.1–0.2 ms/iter, 5–10× the WASM CPU. `diagBase`, `nbTable`, CSR face lists stay device-resident across outer iterations; only per-face `h,Tf` arrays (E2's are per-face varying, unlike the preview's uniform scalars) re-upload per outer iteration (~`2 \cdot 4 \cdot nFaces` B ≈ 1 MB — nothing). CPU-f64 backend: identical algorithm, OpenMP `schedule(static)` with per-thread partials combined in fixed thread order.

### 4.5 The coupled CHT solve (sidecar workload)

Fixed-point map **`G: T_w \to T_w'`** over the wetted-face wall-temperature vector (`size = \Sigma nFaces`):

1. **Channel march (CPU, f64, per channel):** given inlet `(P, h, mdot_i)`, march stations with fixed step (station spacing from geometry): local `x` from `(P, h)` via table interpolation (monotone cubic on the fixed 256-point grid — fixed knots ⇒ deterministic); local boiling coefficient via Gungor–Winterton (E1's correlation module, ported to C++ verbatim constants); two-phase ΔP homogeneous (McAdams) per station; wall heat flux `q'' = h_{2p} \cdot (T_w(s) - Tsat(P(s)))` using the current wall field sampled per face→station map; update `h_{j+1} = h_j + q'' \cdot perimeter \cdot \Delta s/mdot_i`, `P_{j+1} = P_j - \Delta P_j`. Outputs per channel: `h_{2p}(s)`, `Tsat(s)`, exit state.
2. **Flow split (CPU):** solve `\Delta P_i(mdot_i) = \Delta P_{common}\ \forall i`, `\Sigma\, mdot_i = mdot_{total}` by damped Newton on `[\ln mdot_{1..N-1}]` (mdot_N eliminated), analytic-free FD Jacobian, fixed 12-iteration cap, damping 0.7, converge `\lvert \Delta P_i - \bar{\Delta P} \rvert/\bar{\Delta P} \leq 1e-4`. Deterministic: fixed start (equal split), fixed caps.
3. **Conduction (GPU f64):** Robin faces get `h = h_{2p}(face)`, `Tf = Tsat(face)`; solve to relRes 1e-8; extract `T_w'` at wetted faces.

**Acceleration:** Anderson(m = 3) on `f(T_w) = G(T_w) - T_w`, first 2 iterations plain Picard with `\omega = 0.5`. Least-squares via QR on the m difference columns with column drop when R diagonal ratio > 1e8; mixing `\beta = 1`. Safeguard: if `\|f\|_\infty` grows two consecutive iterations, flush Anderson history and halve ω (floor 0.125). Convergence: `\max \lvert \Delta T_w \rvert \leq tolWallK\ (1e-3\ K)` AND energy closure `\lvert Q_{load} - (\Sigma_i\, mdot_i \cdot (h_{out,i} - h_{in}) + Q_{ambient}) \rvert \leq 0.1\% \cdot Q_{load}`. Hard cap `outer.maxIterations = 50` ⇒ `CHT_OUTER_NO_CONVERGENCE` (critical) with best iterate returned. All Anderson algebra CPU f64 fixed order ⇒ rerun-deterministic. Boiling-curve steepness near dryout is clamped (`h_{2p}` bounded to [50, 2e5] W/m²K with a `CHT_H_CLAMPED` info warning) — dryout is *flagged* (`x > x_{crit}` per Kandlikar-style threshold), not modeled.

**Transient (stretch, own gate):** backward Euler, `(A + M/\Delta t) \cdot T^{n+1} = (M/\Delta t) \cdot T^n + b(T^{n+1}_{coupled})` with `M_{ii} = \rho \cdot cp \cdot dx^3`; per step, run the §4.5 outer loop warm-started from the previous step (typically 2–4 iterations); channel side quasi-steady (refrigerant transit ~0.1–1 s `\ll` plate thermal time constant ~`\rho cp V/(hA)` ~ 30–300 s — stated assumption, checked and warned if `\Delta t < 5 \cdot transit`). `dtSchedule` is an explicit input array (e.g. 0.25 s × 20, then ×1.3 geometric to 5 s) — fixed schedule, deterministic. Streamed `chtFrame {t, T(f32 downcast for transport), channelStates}` per step; final field f64.

### 4.6 Segmented line march (`src/engine/cycle/lineSegments.ts`, pure)

```ts
export interface SegmentMarchResult {
  dPtotal: number;
  states: Array<{ P: number; h: number }>;   // AFTER each segment, length = N
}
export function marchLine(
  segments: LineSegment[], parent: LineSpec, mdot: number,
  inlet: { P: number; h: number },
  props: (key: 'D'|'V'|'T'|'Q', P: number, h: number) => number, // injected, cache-backed
  phase: 'vapor' | 'liquid' | 'twoPhase',
): SegmentMarchResult;
```

Single fixed forward sweep, no iteration: per segment `i` — flash `(P_i, h_i) \to \rho, \mu` (two-phase: homogeneous `\rho_h`/McAdams `\mu` at local x); `\Delta P_i = singlePhaseDP/twoPhaseDP(mdot, seg-as-LineSpec, \ldots)` with the segment's own `bendAngle` as equivalent length; `h_{i+1} = h_i + heatGain_i/mdot`; `P_{i+1} = \max(P_i - \Delta P_i, 0.6 \cdot P_{inlet})` (cumulative floor clamp + `SUCTION_DP_EXCESSIVE` reuse). Integration point: **inside pass 2 of the existing fixed two-pass** in `evalCycleCore` — segments replace the single lumped `lineDP` call per line when present; pass count and unknowns unchanged ⇒ FD-Jacobian smoothness and byte-identical determinism preserved (no-segments specs never touch this code). Error vs exact ODE integration is `O((\Delta P_{seg}/P)^2)` *per segment* — i.e. the lumped model's error divided by ~N. Cap-tube semantics unchanged in form: `capTubeMassFlow(d, L, rho3′, P3′, P_exit, subcoolEff)` where `P_{exit} = Pe + \Delta P_{2ph,marched}` — only the quality of ΔP improves. Charge: `charge.ts` iterates segments at decoration time using each segment's post-state (Zivi in two-phase) → `ChargeItem.perSegment`. Router writeback (`routeSync`): one segment per straight leg, terminating fillet's arc length appended to its leg, `bendAngle` = that fillet's angle; deck transitions and user waypoints are legs by construction; count ≤ 64 enforced by deterministic merge of shortest adjacent pairs (index order) — in practice routes have < 20 legs. `sanitizeEdgeLine` extended for `segments` (finite/positive/count/aggregate-consistency, else drop segments and keep aggregates).

---

## 5. Test plan (hand-calculable anchors)

**Protocol/backend (CI, always):**
- `resolveBackend` truth table (12 cases: prefs × caps).
- Worker rejects `runPlate backend:'webgpu-preview'` when no adapter → typed error, no hang.
- appStore: `setPlateResult` throws/ignores on `grade:'preview'`; previewField never serialized into designs.
- Protocol round-trip: encode/decode sidecar frames of every kind, byte-exact, including 0-length payloads and 8-byte alignment.

**GPU preview correctness (CI via headless Chromium + `--enable-unsafe-swiftshader`, small grids ≤ 20k cells; job initially allow-failure, promoted to required after 2 stable weeks):**
- 1D anchor: 1×1×N column, Robin (h, Tf) at bottom, Q at top. Discrete exact solution is linear: `T_k = Tf + Q/(h \cdot dx^2) + Q \cdot k/(k_{th} \cdot dx)`; GPU field matches to 1e-3 K.
- Uniform-flux slab anchor: full-footprint source ⇒ `Rjc = 1/(h \cdot A) + (t - dx)/(k \cdot A)` (cell-center to cell-center) within discretization; GPU vs analytic ±0.5%.
- Parity: sample plate at 2 mm (few k cells), both paths to tol 1e-6: `\lvert T_{gpu} - T_{cpu64} \rvert_\infty \leq 0.02\ K`.
- Determinism: two identical preview sessions → byte-identical final `T` (same SwiftShader device).
- Patch semantics: patch mid-solve → final field identical to fresh session with patched input (warm start must not change the converged answer beyond 1e-3 K).

**GPU preview acceptance (local, real 6800M — `scripts/validate-gpu.mjs`, run before flipping preview default on):**
- Sample plate at 0.5 mm (~300–600k cells), tol 1e-4: `\lvert T_{f32} - T_{f64} \rvert_\infty \leq \max(0.05\ K, 1\% \text{ of } (Tmax - Tcoolant))`; `\lvert Rjc_{preview} - Rjc_{f64} \rvert \leq 2\%`; converge < 0.5 s.

**Sidecar parity goldens (CI runs the CPU-f64 backend — no GPU needed; HIP variants local-only):**
- Golden fixtures: sample plate 1 mm and 0.5 mm, asymmetric 3-source load, ambient on/off — solved by WASM f64, fields committed. Gates (FMA/reduction-order aware): `\lvert \Delta T \rvert_\infty \leq \max(1e-3\ K, 1e-4 \cdot (Tmax - Tcoolant))`; `Rjc/Tmax \leq 0.1\%` relative; iteration counts within ±10%. Rerun-determinism: sidecar twice → byte-identical.
- Frame fuzz: truncated/oversized/garbage frames → error frame, process survives.

**CHT (sidecar tests, CPU backend in CI):**
- Single straight channel, uniform imposed q″, constant-property table stub: `\text{exit enthalpy} = h_{in} + q'' \cdot perim \cdot L/mdot` exactly (march conservation, 1e-12).
- Flow split anchor: 2 channels, D and `1.2 \cdot D`, laminar constant-property ⇒ analytic split `mdot \propto D^4` (Poiseuille); Newton result ±0.1%.
- Outer loop: manufactured problem with prescribed `h(T_w) = h_0 + c \cdot (T_w - Tsat)` (mildly nonlinear, contraction) → Anderson converges ≤ 8 iterations, Picard-only ≤ 25; both reach same fixed point ±1e-3 K.
- Energy closure ≤ 0.1% on the sample plate with real R134a tables.
- Transient gate: solid copper block (no channels, fixed h) step response vs analytic lumped capacitance `T(t) = Tf + (T0 - Tf) \cdot e^{-t/\tau}`, Biot < 0.1 case: ±1% at `t = \tau, 2\tau, 3\tau`; global energy conservation over a pull-down ±0.5%.

**Segments (pure + WASM integration, CI):**
- Identity anchor: uniform-property line split into N equal segments with matching bend distribution ⇒ `\Sigma \Delta P_i = \text{lumped } \Delta P` to 1e-12 relative (same f, same total `L_{eq}`).
- 2-segment hand case with stubbed props (`\rho_1 = 10`, `\rho_2 = 8\ \text{kg/m}^3`, fixed μ): total ΔP equals hand Darcy sum exactly.
- Real R134a 6 m suction line, 8 segments with 30 W distributed: `\Delta P_{seg} > \Delta P_{lumped}` (density falls ⇒ local gradient rises), and `\lvert \Delta P_{seg} - \Delta P_{lump} \rvert/\Delta P_{lump} \leq 2 \cdot (\Delta P/P)` (the `O((\Delta P/P)^2)`-per-segment bound aggregated).
- Byte-identical determinism test still green for all no-segment specs; segmented cascade converges deterministically twice.
- `sanitizeEdgeLine`: NaN segment, count 65, 5% aggregate mismatch → segments dropped, aggregates kept, warning emitted.

---

## 6. Milestones (every task tiered)

> **SUPERSEDED (2026-07-05).** "Lane C" below (shell + sidecar) is replaced by Track C in
> `docs/PLAN-E1-native.md` (native C++/Vulkan/ImGui application, no shell/sidecar process split).
> "Lane B" (WebGPU f32 preview) survives as the optional, demoted milestone W1 in the same plan.
> "Lane S" (distributed line segments) is unaffected and maps to Track B there. Kept verbatim below.

**W0 — Protocol rev + backend plumbing (≈2 d)** — gate: all existing tests green; capability probing works in Chromium and degrades in Firefox.
- protocol.ts rev 2 + types.ts provenance + appStore backendPrefs/slots **[F]** — contract files, cross-module.
- Worker capability probe + `runPlate` backend dispatch + client `startPreview` scaffolding **[O]** — touches worker internals, needs care with the pending-map/streaming semantics.
- Backend status chips (TopBar) + PlateLab preview badge component **[S]** — presentational, store-driven.

**Lane B — WebGPU f32 preview (≈6–8 d total)**
- B1 GPU device module + kernels + one-shot PCG (`runPlate` on GPU) **[O]** — the numerics design above is prescriptive (kernels, chunking, reductions enumerated); Opus implements against SwiftShader acceptance tests; **[F] reviews** the reduction/determinism code paths.
- B2 Preview session engine (patch coalescing, warm start, streaming cadence) **[O]** — stateful worker machinery with the determinism rules fixed by this spec.
- B3 PlateLab live wiring: drag heat source → patch; previewField → Viewport3D paint; badge + "not fully converged" state **[O]** — R3F/store transient-update discipline needed.
- B4 CI: SwiftShader browser-mode vitest job + check-bundle GPU markers + gpu chunk budget **[S]** — mechanical CI work from an exact spec.
- B5 Local validation script `validate-gpu.mjs` + acceptance run on the 6800M **[S]** — scripted measurement, thresholds given.

**Lane S — Distributed line segments (≈3–4 d, parallel with Lane B)**
- S1 types.ts LineSegment rev + compile.ts mapping + routeSync segment emission + sanitization **[F]** — three contract files touched at once.
- S2 `lineSegments.ts` march + `evalCycleCore` integration (pass-2 splice) **[F]** — thermo-critical solver internals; the two-pass/determinism invariants are load-bearing.
- S3 Charge per-segment + LineDrops.profiles decoration + warnings **[O]** — decoration-time, hand-checkable, no residual involvement.
- S4 Segment test suites (identity, hand cases, integration) **[O]** — tests-from-spec with exact anchors above.

**Lane C — Shell + sidecar (starts after B2; C0 immediately)**
- C0 **HIP/Vulkan probe on the real box (≈1 d, runs first, in parallel with Lane B)** **[O]** — scripted: install Windows HIP SDK, compile daxpy+CG microbench for gfx1031 (also try `HSA_OVERRIDE_GFX_VERSION`-equivalent), run bandwidth test; same for Vulkan `shaderFloat64` via a minimal compute pipeline; produce a go/no-go report. Gate for C3's API choice.
- C1 Electron shell: window, Vite integration, preload bridge, native dialogs, packaging (electron-builder NSIS) **[O]**, preload bridge contract **[F]** — the bridge is a security boundary and a contract.
- C2 Sidecar skeleton: CMake project, stdio frame codec (C++ mirror of frames.ts), CPU-f64 conduction core (deterministic OpenMP), supervisor in shell main (spawn/handshake/ping/respawn), parity goldens, CI job (windows-latest MSVC compile + ctest + golden parity) **[F]** for frames contract + supervisor semantics, **[O]** for the CPU CG port (mechanical transliteration of fdm.ts) with **[F] review** of reduction determinism.
- C3 HIP f64 conduction backend (or Vulkan per C0) + `validate-sidecar.ps1` local gate + optional Linux ROCm-container compile-only CI job **[O]**, **[F] review**.
- C4 Coupled CHT steady (requires E1 shipped): channel-march port to C++, flow split, Anderson outer loop, FluidTables generation worker-side, `runCht` end-to-end **[F]** for the coupling loop + FluidTables contract (thermo-critical, cross-language), **[O]** for the correlation/march port against E1's TS reference outputs as goldens.
- C5 Transient (stretch, own gate): backward-Euler stepper + dtSchedule + chtFrame streaming + PlateLab playback **[O]** implementation against the analytic gates, **[F]** design sign-off before start.

CI gates per milestone: W0/S — existing 146+ tests green, byte-identical determinism test green; B — bundle gates extended (eager worker chunk WGSL-free, gpu chunk < 60 kB, three chunk still WebGPU-free), SwiftShader job; C2 — sidecar CI job (compile + ctest + CPU-f64 golden parity) required; C3+ — local validation scripts are the gate (documented in the milestone as "user runs on the box, report attached"), CI stays compile-only for GPU code.

## 7. Sequencing rationale

**Lane B first.** (1) Zero new toolchain — pure TS/WGSL inside the existing repo, CI-testable via SwiftShader from day one. (2) It ships the *demo that is the pitch* ("drag the heat source, watch it re-converge") on the existing browser build. (3) The WGSL PCG is the structural prototype of the HIP f64 solver — kernel inventory, chunking, deterministic reductions all carry over, so Lane B de-risks Lane C's hardest numerics. (4) Lane C's payoff (truth-grade CHT) is gated on E1's channel physics existing anyway; a sidecar before E1 would only accelerate plain conduction, which WASM already solves in seconds. The single exception: **C0 (HIP probe) runs immediately** — it is one day, needs only the user's box, and its answer (HIP vs Vulkan) determines C3's shape; waiting would put a hardware unknown on the critical path.

## 8. Risk register

| # | Risk | Mitigation |
|---|---|---|
| R1 | gfx1031 unsupported/broken in Windows HIP SDK | C0 probe before any HIP investment; Vulkan `shaderFloat64` fallback (AMD Windows driver supports it on RDNA2); worst case CPU-f64 sidecar still ships (2–4× WASM) and the architecture is unchanged |
| R2 | WebGPU-in-worker unavailable outside Chromium | Capability probe + graceful "preview off" fallback; Chromium is the stated browser target; Electron pins it for the pro surface |
| R3 | f32 PCG stagnation on high-contrast plates | True-residual restarts every 200 it; stagnation stop with `converged:false` + visible badge state; preview never feeds engineering numbers (D2) so worst case is a rougher picture |
| R4 | SwiftShader CI flakiness | Job allow-failure for 2 weeks, then required; tests sized ≤ 20k cells with generous timeouts |
| R5 | Protocol drift between worker protocol and sidecar frames | Single TS source (`frames.ts`) with shared golden frame fixtures consumed by both vitest and ctest; integer `protocolRev` handshake; incompatible ⇒ supervisor reports, never silent |
| R6 | Electron IPC copies (no ArrayBuffer transfer) throttling transient streams | Stream frames as f32 downcasts (~2.4 MB at 600k), final field f64 once; measured gate in C2 (≥ 100 MB/s end-to-end or switch bridge to MessagePort) |
| R7 | Anderson divergence on steep boiling curves near dryout | h clamps + `CHT_H_CLAMPED`; safeguarded restart + ω halving; hard 50-iteration cap with best-iterate return and critical warning — never hangs, never NaNs |
| R8 | Per-segment props calls slow the Newton solve (propsCache exact-key misses) | Segment counts ≤ ~20 and only 1 flash/segment/eval; measured budget: < 5k extra props calls/solve (~100 ms). If profiling disagrees, switch marches to FluidTables interpolation (already built for the sidecar) — a contained change |
| R9 | Preview warm-start nondeterminism (patch timing changes chunk boundary) | Warm start defined as "state at last *completed* chunk" (chunk = 25 iterations, fixed); patch application is deterministic given the message order, which the id-ordered protocol preserves; acceptance test asserts patched-session ≡ fresh-session within 1e-3 K |
| R10 | Bundle regressions (GPU code leaking eager) | check-bundle marker gates extended (WGSL markers in eager worker chunk, gpu chunk budget) — same discipline that already guards three-webgpu |

## 9. Open questions (user-level)

1. **Browser preview tier scope:** is Chromium-only acceptable for the WebGPU f32 live preview (Firefox/Safari users get solve-on-drag-end CPU behavior, no live streaming), given the Electron shell is the pro surface?
2. **Sidecar GPU vendor scope at first release:** AMD-only (HIP, matching your box) with CPU-f64 for everyone else acceptable, or is cross-vendor Vulkan-f64 a launch requirement for the shell? (Affects whether C3 targets HIP, Vulkan, or both.)
3. **Shell distribution posture for v2.x:** internal/unsigned builds only (you + Thermetery bench), or distributed to clients — which pulls in code signing, auto-update infrastructure, and installer polish as real milestones?

> Resolved 2026-07-05 (see `docs/PLAN-E1-native.md`): Q2 resolved as cross-vendor Vulkan f64 required
> (not AMD/HIP-first); the shell question (Q1/Q3) is moot — there is no shell, only the native app,
> whose distribution posture (Windows-only, internal builds first) follows the plan's Track C scope.

---

### Critical Files for Implementation
- C:\Users\Administrator\cryobench\src\engine\worker\protocol.ts
- C:\Users\Administrator\cryobench\src\engine\types.ts
- C:\Users\Administrator\cryobench\src\engine\plate\fdm.ts
- C:\Users\Administrator\cryobench\src\store\appStore.ts
- C:\Users\Administrator\cryobench\src\engine\cycle\loopModel.ts
