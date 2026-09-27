> **Provenance.** Authored 2026-07-05 by the E2-kickoff planning panel (seat 3 of 3: native
> application, N3 + N4), verified against as-built code at HEAD `04efbc5`. Status: **adopted**
> with `docs/PLAN-E2-kickoff.md`. Executor brief for N3.0–N3.3 and N4.0–N4.4. Assumes the
> foundation lane (docs/design/v3alpha-native-foundation.md) exists when N3 starts.

---

# Cryo Studio Native — N3 (ImGui shell) + N4 (CHT lab), v3.0-alpha back half

## 0. Requests handed to the foundation lane (cost it ~0, unblock N4 gates)

- **R1 (fp flags, load-bearing for bit-exact gates):** engine targets compile with FMA
  contraction OFF on both toolchains — GCC `-ffp-contract=off` (GCC defaults to `fast` at
  -O2), MSVC `/fp:precise` + `#pragma fp_contract(off)` forced-include — plus a ctest
  contraction canary. Without this, cross-compiler bit-exactness of voxelize/geodesic is a lie.
- **R2 (goldens):** the validation ledger must include the per-module E1 golden files of §2.2
  (scheduled as M10.4, `scripts/export-e1-goldens.mjs`). JS `JSON.stringify` emits
  shortest-round-trip doubles and nlohmann parses via `strtod` ⇒ f64 survives bit-exactly; no
  hex-float encoding needed.
- **R3 (lineLoss surface):** N2.2 exports `singlePhaseDP`, `twoPhaseDP`, `ziviMeanDensity`
  from a reusable `lineLoss.hpp` (the E1 march calls them per bin with a synthetic
  `LineSpec {length: ds, innerDiameter: Dh_j, bendCount: 0}`).
- **R4 (device shape):** N1.3 keeps instance/device creation in one swappable module so a
  present-capable graphics queue can share the VkDevice (N3.0 owns the unification).

Dovetail decision: the plate march keeps its own SatTable (128 log-spaced points,
Fritsch–Carlson in `\ln P`, PCRIT_FRACTION 0.95, drop/back-fill rules of `satTable.ts`) ported
1:1 — it does NOT reuse N2.1's 256-pt FluidTables (that shape serves the cycle engine).

## 1. N3 — application shell

### N3.0 — device unification + main loop (new sub-milestone; zero-copy viz forces it)

- GLFW `GLFW_NO_API` window; surface via `glfwCreateWindowSurface`; device pick = N1.3
  requirements (`shaderFloat64`) + present + swapchain + dynamic rendering (or core 1.3). On
  RDNA2 one universal queue family covers graphics+compute+present.
- **Queue policy v1:** one VkQueue, mutex-guarded submissions, ordered with timeline
  semaphores. Solver compute is chunked (K iters per command buffer), so render submissions
  interleave between chunks. Escape hatch (contained): RDNA2 async-compute queue family if
  frame hitches appear.
- Frame loop: poll → ImGui new frame → panels → record render → present; 2 frames in flight;
  FIFO (vsync); swapchain rebuilt on resize/minimize-restore.
- ImGui: vendored docking pin, `imgui_impl_glfw` + `imgui_impl_vulkan`,
  `ImGui_ImplVulkan_LoadFunctions` wired to volk (required — VK_NO_PROTOTYPES).
- **.ini policy:** `io.IniFilename` → `%APPDATA%\CryoStudio\imgui.ini` (fallback exe dir,
  portable mode). Default layout built programmatically with DockBuilder when absent; a
  layout-version marker in our own `settings.json` (same dir; also recent files + prefs)
  forces a rebuild when the panel set changes; "View → Reset layout" deletes and rebuilds.
  Never disable ini persistence.

### N3.1 — design open/save + STL import

- **Format:** design JSON v4 (v3 + LineSpec.segments from M11); loaders accept 1–4, writer
  emits 4. Parity traps ported verbatim: key-scoped `Infinity ⇄ "Infinity"` transform;
  unknown node `kind` rejects the file; dangling edges drop silently;
  sanitizeEdgeLine/sanitizeWorkshop semantics.
- **Document-preserving save:** the parsed `nlohmann::json` document is the backing store;
  UI edits patch INTO the document (v3.0-alpha edits only the `plate` section); save
  re-serializes the patched document; sanitized typed views (N1.1) feed the engine. Sections
  the native app doesn't model round-trip losslessly — buys Gate C3's round-trip property
  now. `meshName` mirrors the web (geometry not serialized; "re-import STL <name>"
  affordance on load).
- **File dialogs:** Win32 `IFileOpenDialog`/`IFileSaveDialog` (COM) behind a ~150-line
  `FileDialog` interface. No new third_party dep.
- **STL: port `stl.ts` verbatim as the single parser** (133 lines, dependency-free). Exact
  semantics are load-bearing for voxel parity: binary detection FIRST
  (`byteLength == 84 + 50·n`, LE u32 at offset 80 — some binary exporters begin with
  "solid"), ASCII fallback, identical degenerate-triangle predicate (`!(|e1×e2|² > 0)` —
  negated form catches NaN), f32 storage with identical double→float rounding (`strtod` then
  `(float)` cast ≡ JS `Number()` then Float32Array store). Landed in N3.1, shared with N4.1.
  Fixture corpus from `stl.test.ts` + pathological tokens (`1e+5`, leading `+`, `Infinity`,
  empty); divergence resolves TOWARD TS behavior.

### N3.3 — solver off the UI thread (new sub-milestone)

- One dedicated solver `std::thread` with an SPSC job queue: {SolveCycle, SolvePlate,
  SolveCHT, BuildSatTable, Cancel}. CoolProp and table building live on this thread (native
  analogue of "the worker owns props").
- Progress: `{pct, note}` in a mutex-protected slot + dirty flag; UI polls once per frame.
- **Result handoff without copies:** `std::shared_ptr<const PlateSimResult>` (host arrays) +
  `GpuFieldHandle {VkBuffer/VkImage, timelineValue, generation}` for the device-resident
  field. UI swaps the pointer; renderer waits on the timeline value. Retired GPU handles go
  to a frame-retirement queue.
- Cancellation: atomic flag checked ONLY at outer-iteration and CG-chunk boundaries — cancel
  abandons the run, never alters iterate math.

### N3.2 — chrome, error surfaces, credits

- **Panels (first boot):** menu bar (File/Solve/View/Help); dockable: Plate & Channels
  (material, coolant BC, load map, channel spec: graph-restricted refrigerant list + manual
  override, ṁ, P_in, x_in, port regions, correlation, maxOuter), Run (backend GPU-f64/CPU-f64,
  progress, SolveAudit table), Results (Tmax/TbaseAvg/Rjc/energy + per-channel table with
  AccuracyClass badges), Warnings, Viewport (N4.4), Log/status bar. Design Explorer read-only
  in v3.0-alpha (2D builder stays web).
- **Error tiers (fixed rule):** (1) status bar — transient info/progress only; (2) Warnings
  panel — every SimWarning with severity chips, never modal; E1→E0 degradation = persistent
  banner in Results; (3) modal ONLY for: file open/parse failure, STL unreadable, Vulkan
  device loss ("continue on CPU backend"; GPU buffers invalidated, CPU results stay valid),
  crash handler.
- **Credits/licenses:** fed from `native/third_party/MANIFEST.json` + full license texts,
  embedded at build time via CMake-generated .cpp (raw string literals, chunked under MSVC's
  64 KB limit). A ctest hash-compares the embedded manifest to the third_party tree so the
  screen cannot go stale. Include CoolProp fluid-data provenance.

## 2. N4.1 / N4.2 — module-by-module port

### 2.1 Module map (one .hpp/.cpp per TS module, same names/constants)

| C++ (`native/libs/…/plate[/channels]`) | TS source | Verbatim-carry list |
|---|---|---|
| `stl` (landed N3.1) | stl.ts | detection order, degenerate predicate, f32 storage |
| `voxelize` | voxelize.ts | MAX_TOTAL_CELLS 2.5M / MAX_SOLID_CELLS 600k, gridDim epsilon, JITTERS, `JITTER_Y_FACTOR = 0.7548776662466927`, signed-winding intervals, zEps collapse, classifyVoids, collectBoundaryFaces (incl. wettedVoid, bottom-plane exclusion), findLoadedCells |
| `sample` | sample.ts | 5-bore sample plate generator |
| `label` | label.ts | classifyVoidsSealed (seal mask, seed scan order), labelComponents (first-encounter ids, iterative stack), resolvePorts (leak detection incl. 6-adjacent case, mouth assignment smallest-adjacent-id, sphere snap 3×r with strict-less linear-index tie-break, warning codes/severities) |
| `geodesic` | geodesic.ts | DistHeap lexicographic (dist, lin), chamfer weights `1/\sqrt{2}/\sqrt{3}`, nBins `clamp(\lceil L/dx \rceil - \epsilon, 10, 200)` with ceil-guard epsilon, smooth3 endpoint rule, A floor `dx^2`, fillZeroPerimeter fwd/back, one-face Dh fallback, **median**-based branched test |
| `satTable` | satTable.ts | build (128 pts, `0.95 \cdot Pcrit`, row-drop + sigma back-fill, MIN_VALID 8) on native PropsAPI; Fritsch–Carlson in `\ln P`; sticky clamp flags |
| `correlations` | correlations.ts | every constant + guard: X_MIN 1e-6, `Re_L \geq 50`, Cooper g/mol convention, Fr < 0.05 / < 0.04, KANDLIKAR_FFL + 1.63 fallback, Zuber 0.131 |
| `wallFlux` | wallFlux.ts | Q_HARD_CAP 1e7, WALL_FLUX_BISECTIONS 40, ln-bisection shape, bracket `[0.1 \cdot h_L \cdot \Delta T, \min(1e7, 0.8 \cdot q_{Zuber})]`, runaway/clamp semantics, `\Delta T \leq 0` path |
| `march` | march.ts | exact energy update, lagged-P sat sample, bin-mean quality friction, homogeneous acceleration `A[min(j+1, n−1)]`, pressure floor, Zivi charge, exit-state rules |
| `flowSplit` | flowSplit.ts | 0.7 damping, FD `1e-3 \cdot \dot{m}`, ±50% clamp, floor `0.02 \cdot total/N` + exact-mass rescale, cap 12, spread < 1e-3 PRE-update exit, negative-slope magnitude surrogate + ledinegg, slope floor `1e-9 \cdot \max(dP,1)/\dot{m}`, warm-start validation + rescale, single-channel zero-iteration contract |
| `hField` | hField.ts | X_ONSET 0.05 / X_DRYOUT 0.95 / X_EXIT_WARN 0.90, blends, GW validity envelope flags, Kandlikar ΔT-independent path, dryout stats + marginK (chf ⇒ 0) |
| `couple` | couple.ts | §3 (wholly N4.3) |
| `warnings` | channels/warnings.ts | codes + severities (goldens gate on order-normalized sets) |

**Container rules (JS→C++ audit):** typed arrays → `std::vector<double/int32_t/int16_t/
uint8_t>`. Porting rule written down: *any associative container whose iteration order could
affect output must be replaced by index-ordered dense arrays.* `geodesic.cellPos` → dense
int32 position map. Robin per-cell accumulation sums **in robin-array order** (float addition
order is observable).

### 2.2 Per-module goldens consumed (`validation/golden/modules/<module>/*.json`, M10.4)

Self-contained per case (inputs embedded, incl. the exact SatTable — the synthetic
constant-property table from couple.test.ts AND a real R134a table dumped from the TS builder):

- `stl/` — fixture meshes → triangle count, f32 positions (bit-compared), error cases.
- `voxelize/` — sample plate 1 mm + 0.5 mm + small synthetics: nx/ny/nz/origin, solidCount,
  full `solid` (small) + byte hash (large), classifyVoids cls, wetted/wettedVoid/
  exteriorUnwetted, findLoadedCells, warning codes.
- `label/` — sealed cls, compId, count, fedChannelIds, mouth cells; leak case, sphere-snap
  case, unfed-component case.
- `geodesic/` — per channel: nBins, ds, L, sOfCell, binOfCell, binOfFace, A, Pw, Dh, volume,
  avgDh, branched; sample-plate hand anchors (A = 2e-5 m², Pw = 18 mm, Dh = 40/9 mm,
  L = 56 mm) restated as absolute asserts.
- `correlations/` — the five panel anchor vectors with intermediates + ~200-pt quasi-random
  sweep inside/at validity edges (Fr < 0.05 branch, ReL clamp, x clamps, qpp = 0, pr → 1).
- `wallFlux/` — solveWallFlux sweeps incl. ΔT ≤ 0, runaway/chf, sigma ≤ 0. **Generator rule:
  reject cases where the root sits within 1e-6 rel of the bracket cap** (sign-flip ambiguity
  under libm drift).
- `march/` — march.test.ts synthetic cases: full P/h/x/Tf/G profiles, exit state, dP, charge,
  pressureFloored.
- `flowSplit/` — synthetic ΔP(ṁ) shapes (incl. Ledinegg non-monotone) + sample-plate split:
  final mdot/dP/dPCommon/spread/iterations/converged/ledinegg/ratio. Generator asserts exit
  spread < 0.9×tol (margin against iteration-count flips).
- `couple/` — full sample-plate coupled solves (synthetic + R134a): **per-outer trajectory
  {fNorm, qRes, cgIterations}** (strongest drift detector), final PlateChannelsResult (all
  profiles), audits, warning-code set, Tmax/TbaseAvg/Rjc/energyBalance, T-field at a fixed
  200-cell sample-index list + full-field hash.

### 2.3 Tolerance gates per module (honest w.r.t. GCC/MSVC libm; fp-contract off per R1)

With contraction off, `+ − × ÷ √` are IEEE-exact per op on both compilers; drift enters ONLY
through libm (`pow/log/log10/exp`, few-ulp differences UCRT vs mingw).

| Module | Gate | Rationale |
|---|---|---|
| stl | bit-exact (f32 memcmp) | double→float rounding identical |
| voxelize, classify, faces, label | bit-exact (integer arrays) | no libm in the decision path (`\sqrt{2}/\sqrt{3}` correctly-rounded constants) |
| geodesic | bit-exact (sOfCell doubles bit-equal; ints equal) | chamfer sums are ± × only |
| satTable interp | `\leq 1e-14` rel per sample | one `log` per query |
| correlations | `\leq 2e-13` rel per output; non-libm intermediates (Bo, `Re_L` pre-pow, Fr) bit-exact | ~10 chained pow/log at few-ulp |
| wallFlux | qpp/h `\leq 1e-9` rel; chf flag exact (cap-edge screened) | 40 ln-bisections leave ~2e-11 bracket |
| march | profiles `\leq 1e-11` rel; dP `\leq 1e-10`; charge `\leq 1e-11`; pressureFloored exact | ≤200-bin accumulation of 1e-13-class errors |
| flowSplit | primary: iteration count equal AND `\dot{m} \leq 1e-9` rel; documented fallback if a count flips despite margin screening: `\Delta P \leq 1e-9` rel, `\dot{m} \leq 1e-6` rel, flags equal | data-deterministic tolerance exit |
| couple (CPU conduction) | outer count equal; per-outer `fNorm \leq 1e-6\text{ K}`; `duty/\dot{m}/dP \leq 1e-6` rel; exit `x \leq 1e-8`; T-field `\lvert \Delta \rvert_\infty \leq 1e-4\text{ K}`; warning sets identical | CG reduction order differs (threaded trees vs JS sequential) ⇒ 1e-9-class noise amplified through ~12 outers; exits sit far from thresholds (gain 0.6–0.83) |

Both toolchains run the same suites (MSVC CI, GCC scripted local). A gate failing on exactly
one compiler = a libm-drift finding: widen THAT module's gate only, with [F] sign-off — never
global, never per-compiler goldens.

### 2.4 Harness

One test binary per module family (`test_voxelize` … `test_couple`), mini-assert harness (no
new deps). Binary takes the goldens dir; CMake registers one ctest per golden file
(configure-time GLOB; re-run cmake when goldens are added). Comparators: `bitEqual` (memcmp
with NaN canonicalization), `approxRel`, array diff with index-of-first-divergence + worst
ulp distance. Determinism: each module run twice in-process, memcmp; couple also 1-thread vs
N-thread. Grep-guard ctest: no `time(`, `rand(`, `std::random`, `std::chrono` in solver paths.

## 3. N4.3 — coupled CHT steady (Picard, GPU conduction) [F]

### 3.1 Verbatim port of couple.ts (e1-0.1.0)

Constants/structure exact: OMEGA_Q 0.5 (duty under-relax; **E/S lag flux reads the RAW
previous extraction `prevQraw`, the march reads the relaxed Q**), PICARD_OMEGA 1.0,
SAFEGUARD_OMEGA 0.25 after 2 consecutive `\|f\|_\infty` growths (streak resets after firing), W_TOL_K
0.05, Q_TOL_REL 0.01 with the `\max(\lvert prev \rvert, 0.02 \cdot \max(appliedPower,1))` denominator, cap
min(30, max(2, spec.maxOuterIterations ?? 12)), best-iterate fallback +
CHANNEL_OUTER_NOT_CONVERGED, bootstrap eval with uniform q0, CG ladder 1e-5 → final polish
min(1e-6, input.tolerance) warm-started from the accepted iterate, flow-split warm start via
lastMdot, final duty re-extraction on the polished field, mixed-exit + audit assembly
identical. Provenance: backend 'native', precision 'f64', deterministic 'byte', engineVersion
'e1-0.1.0' (algorithm identity), audits outerCHT|flowSplit|channelMarch|wallFlux|cg.

**Anderson(3)** only behind `--experimental-anderson` (off by default), run against a
**frozen-duty** G evaluation (the TS rejection root-caused duty-state mutation as the noise
source — a native re-attempt is only meaningful with that variable pinned). Results stamped
`accelerator: 'anderson' (experimental)`; excluded from every gate.

### 3.2 GPU/CPU boundary per outer evaluation

1. **CPU:** flow split (marches with relaxed duty), hField (wall-flux bisections at the
   proposed wall field, E/S at RAW lag flux) — pure f64, port-identical.
2. **CPU:** Robin assembly + per-active-cell `\sum hA` / `\sum hA \cdot Tf` accumulation in robin-array order.
3. **Upload (small):** compact (activeCellIndex, hA, hAT) list (~sub-MB); scatter kernel
   rebuilds `diag = diagBase + hA`, `b = bBase + hAT` from static device buffers. Static
   across outers: nbTable, diagBase, Neumann b, active mapping.
4. **GPU:** CG at ladder tolerance, chunked. **x (T field) stays device-resident across ALL
   outers** — warm start = don't touch x.
5. **Download (small):** wall sampling on GPU — gather kernel writes `T[faceSolidCell[f]]`
   (+ loaded-base cells once at the end) into a compact buffer; one sub-MB readback per
   outer. Non-finite → Tcoolant on CPU exactly as sampleWall.
6. **CPU:** duty extraction, qRes/fNorm, relaxation, safeguard — identical code path to the
   CPU-conduction build.

Full-field readback happens ONCE after the final polish (for finalizeResult); the device
buffer is NOT freed — published to N4.4 with a timeline value.

### 3.3 Lifecycle & determinism

Session-scoped (rebuilt on mesh/voxel change): solid mask, active mapping, nbTable, diagBase,
bBase, channelId/sBin uploads. Solve-scoped: x + CG scratch + Robin scatter list + face
gather + persistent-mapped staging ring (2 slots); x double-buffers at publish. Per-backend
byte gate: GPU CG fixed-shape no-atomics reductions ⇒ byte-identical rerun same
device/driver; CPU reductions index-ordered; wall samples exact f64 copies ⇒ the whole
coupled solve is byte-identical rerun per backend. **Cross-backend GPU-vs-CPU is toleranced,
never byte.** Progress emission never feeds math.

Build order: (a) couple.cpp against CPU CG first — trajectory goldens gate here; (b) swap GPU
conduction behind the same ConductionBackend interface; (c) cross-backend parity script on
the 6800M.

## 4. N4.4 — zero-copy field viz [O, F reviews sync/lifetime]

**Definition:** zero-copy = zero HOST round-trip for the rendered field; a GPU→GPU convert
pass is allowed and recommended.

- **Publish pass (compute):** solver f64 T SSBO → R32F 3D image (nx×ny×nz), NaN voids →
  sentinel; runs on the solver timeline after the final solve. The ONLY f64 consumer in the
  viz path — render shaders stay vendor-plain (contains the RDNA2-only-validation risk).
- **Mode A — surface voxels (web parity):** instanced cubes over the surface-voxel set (port
  of extractSurfaceVoxels, CPU, once per session); fragment samples the 3D image
  (temperature) or overlay SSBOs. Z-slice = instance-count cutoff via cumByLayer.
- **Mode B — slice plane:** axis-aligned quad at slice z, nearest-filter sampling
  (voxel-honest; bilinear labeled as smoothing). Strictly better than the web's cutoff.
- **Colormap:** 256-texel 1D LUT generated from the SAME ramp definitions as geometry.ts
  tempColor/qualityColor/channelColor; ctest compares LUT entries against golden RGB triples
  from the TS functions. Range from the CPU-side final field (already downloaded); legend in
  ImGui.
- **Overlays (CPU-born):** full-grid channelId (i32) + sBin (i16) as SSBOs + per-channel
  per-bin profiles (x, hBinMean, qpp) as one flat SSBO with offsets; fragment resolves
  `profile[channelId][sBin]` → LUT. Upload once per solve (≤ ~15 MB), never per frame.
- **Probe:** cursor ray → CPU grid DDA (solid mask host-resident) → voxel index → values from
  CPU-side final field + channel arrays (NO GPU readback in v1): T, channel id, bin, s, x, h,
  q″, local Tsat. Pinned tooltip + probes list.
- **CAD toggle + port gizmos:** translucent STL mesh (own pipeline, auto-hidden after solve
  like the web); port regions as translucent boxes/spheres.
- **ImGui integration:** render-to-texture (dynamic rendering) composited as `ImGui::Image`
  via ImGui_ImplVulkan_AddTexture in a dockable Viewport; resize recreates (throttled). Orbit
  LMB / pan RMB / dolly wheel, web-feel. Chosen over injecting draws into ImGui's pass
  (format/depth decoupling, docking-native).
- **Sync:** renderer waits on the publish timeline value; publish alternates two images.

Acceptance: four overlays + slice + CAD toggle + legend + probe visually match the web lab
(screenshot pair, user-reviewed); probe equals CPU value at 20 scripted voxels (exact);
frame-capture/counter assert of zero per-frame host↔device field transfers; ≥60 fps at the
0.5 mm sample plate; clean across resize/minimize/solve-while-orbiting.

## 5. Gate C2 (amended), tiers, effort, risks

Gate C2 checklist = PLAN-E1-native.md Gate C2 (Amendment 2 wording). Key: module goldens
green on both toolchains; coupled CPU-conduction solve matches TS trajectory (same outer
count, per-outer `fNorm \leq 1e-6\text{ K}`, `\lvert \Delta T \rvert_\infty \leq 1e-4\text{ K}`, identical warnings); invariants natively
re-derived (energy/mass 1e-12, zero-load, mirror `\Delta P \leq 2e-3` — assert ΔP not ṁ, duty ±2%,
energy balance <1%); byte-identical rerun per backend (CPU 1-vs-N-thread, GPU twice);
GPU-vs-CPU `\lvert \Delta T \rvert_\infty \leq 1e-3\text{ K}` + `duty/\dot{m} \leq 0.05\%` toleranced; NO Anderson criterion; perf 1 mm
≤ 5 s / 0.5 mm ≤ 25 s warm-started, GPU not slower than CPU at 0.5 mm; E2E web-saved design
opens/solves/renders/matches.

| Task | Tier | ⚠ | d | Acceptance (summary) |
|---|---|---|---|---|
| N4.0 golden exporter (web repo = M10.4) | F spec, S impl | | 1 | §2.2 files; JSON↔strtod bit-round-trip test; margin screens enforced |
| N3.0 device unification + main loop + .ini | O, F reviews queue/timeline | mild ⚠ | 2 | docking persists; resize/minimize clean; N1.3 kernel runs concurrently with rendering |
| N3.1a design open/save + dialogs + recents | O | | 1.5 | fixtures round-trip; v1–v4 load; unknown-kind reject; Infinity rule; save→load→save idempotent; untouched sections byte-preserved |
| N3.1b STL parser port | S | | 0.5 | stl.test.ts parity bit-exact; malformed corpus |
| N3.3 solver thread + queue + cancel | O, F reviews handoff | | 1.5 | UI responsive during 0.5 mm solve; cancel ≤ 1 outer; 100 solve/cancel stress clean |
| N3.2 chrome + errors + credits | S | | 2 | warnings fixture renders all severities; credits ≡ third_party (hash ctest); modal only on the enumerated list |
| N4.1 voxelize/label/geodesic (+sample) | O | | 3 | bit-exact + canary + determinism reruns |
| N4.2 satTable-interp/correlations/wallFlux/hField/march/flowSplit | O, F reviews constants + wallFlux/march | | 4 | §2.3 table; anchors; grep-guard |
| N4.3 couple port: CPU first, then GPU swap + parity | **[F]** | ⚠ | 4 | Gate C2 items |
| N4.4 viz pipeline | O, F reviews sync/lifetime | ⚠ | 4 | §4 acceptance list |

Total ≈ 23.5 agent-days. Sequencing: N3.0 → {N3.1a ∥ N3.1b ∥ N3.3} → N3.2; N4.1 ∥ N4.2 after
N4.0 + N2.x; N4.3 after N4.1 + N4.2 + N3.3; N4.4 parallel with N4.2/N4.3 against a
synthetic-field generator (a 20-line kernel writing an analytic T field). Mentor priority:
N4.3 > N4.4 > N3.0.

| Risk | Mitigation |
|---|---|
| libm drift breaks golden gates | gates pre-sized (§2.3); fp-contract off + canary; both compilers day one; single-module widening with [F] sign-off only |
| Iteration-count flips cross-compiler | generator margin rules; documented fallback gates; outer thresholds orders above noise |
| ImGui docking pin churn | exact commit pinned; no updates within v3.0; backend init isolated; DockBuilder + flags only |
| RDNA2-only validation | per-device byte + CPU-parity tolerance gates are vendor-portable; viz render shaders avoid f64/subgroup ops; NVIDIA deferred + release-noted |
| STL parity edge cases | pathological-token corpus; divergence resolves toward TS; negated degenerate predicate ported as-is |
| Solver/render queue contention | chunked submits + timeline semaphores; async-compute fallback contained |
| Stale Anderson wording misleads executors | Amendment 2 fixed every stale site (couple.ts/hField.ts headers, e2 doc §4.5/§2.4) BEFORE N4.3 briefs; briefs link only shipped code + this design |
| Hidden JS semantics (finite checks, Int16 sBin, numeric sort order) | port-review checklist per module; determinism reruns; trajectory golden catches behavioral drift immediately |
