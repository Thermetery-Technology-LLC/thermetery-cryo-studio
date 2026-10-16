> **Provenance.** Authored 2026-07-05 by the E2-kickoff planning panel (seat 2 of 3: native
> foundation, N0.2 → Gate C1), verified against as-built code at HEAD `04efbc5` and the
> toolchain/probe artifacts under `C:\Users\Administrator\tools`. Status: **adopted** with
> `docs/PLAN-E2-kickoff.md`. Executor brief for N0.2, N0.3, N1.1–N1.3, N2.1–N2.2, C1 hardening.

---

# Cryo Studio Native — Track C foundation (N0.2 → Gate C1)

N0.1 is **done** (GO; `docs/research/vulkan-f64-probe.md`). Scope here: everything through
Gate C1 (native truth backend proves parity vs WASM goldens, headless).

## D-N1 — Vendoring: commit small deps, submodule CoolProp, pin-and-commit SPIR-V

| Dep | Strategy | SPDX | Gate bucket | Committed size | Notes |
|---|---|---|---|---|---|
| volk | vendored copy (3 files) | MIT | allow | ~50 kB | replaces the probe's hand-rolled loader; `VK_NO_PROTOTYPES` globally |
| VulkanMemoryAllocator | vendored single header | MIT | allow | ~0.8 MB | |
| Dear ImGui (docking, pinned SHA) | vendored trimmed copy (`imgui*.{h,cpp}` + `backends/imgui_impl_{glfw,vulkan}.*`) | MIT | allow | ~2.5 MB | needed at N3; vendored in N0.2, compile-checked from day one |
| ImPlot | vendored copy | MIT | allow | ~1 MB | |
| GLFW | vendored trimmed (`src/`, `include/`, CMakeLists only) | Zlib | allow | ~1.5 MB | |
| Vulkan-Headers | vendored C headers only (exclude vulkan.hpp/RAII, registry) | Apache-2.0 OR MIT | allow | ~4 MB | 1.4.356, matches probe |
| nlohmann/json | vendored single header | MIT | allow | ~0.9 MB | ctest golden/design JSON reader |
| CoolProp | **git submodule**, pinned to the tag matching `coolprop-wasm ^6.6.0` (verify at implementation), with `externals/{fmtlib,msgpack-c,Eigen}` | MIT (core) | allow | 0 in main tree | version-lock to WASM makes the <0.1% props-parity gate honest. Transitives: fmt=MIT, msgpack-c=**BSL-1.0** (allowlist addition), **Eigen=MPL-2.0 → flag bucket**, `EIGEN_MPL2_ONLY` |
| glslang | NOT vendored as source. Committed: `.comp` GLSL + compiled `.spv` (the exact bytes validated on the 6800M). Local recompiles via `~/tools/native-toolchain/glslang`; CI `spirv_current` check downloads pinned glslang (retry+SHA256), SKIPPED if absent | BSD-3/Apache-2.0 | allow (buildTool) | ~20 kB | MSVC CI needs no glslang |

Rationale: pure submodules = 8 network touchpoints per fresh clone on a flaky network;
fetch-with-retry lockfile leaves local clean-builds network-dependent. ~11–20 MB of committed
permissive source is cheap, fully offline, and makes the license gate a plain file check.
CoolProp is the one dep too big to commit and too fiddly to trim; pinned submodule to GitHub
(the reliable host) + CI build caching is the sweet spot. Pre-built committed static libs
rejected (3 toolchains × configs × CRT variants of blobs; gate wants source provenance).

Every `native/third_party/<dep>/` gets `LICENSE` (verbatim upstream) + `UPSTREAM.md` (URL,
tag, commit SHA, archive SHA256, trim description), plus one `native/third_party/MANIFEST.json`:

```json
[{ "name": "glfw", "version": "3.4", "commit": "…", "spdx": "Zlib",
   "licenseFile": "glfw/LICENSE.md", "scope": "shipped" },
 { "name": "Eigen (via CoolProp externals)", "spdx": "MPL-2.0",
   "scope": "shipped", "mplAcknowledged": true, "notes": "EIGEN_MPL2_ONLY enforced" }]
```

## D-N2 — Compiler/CI matrix

- **Local truth toolchain:** w64devkit GCC 16.1.0 + Ninja + CMake from
  `C:\Users\Administrator\tools\native-toolchain` (only compiler on the box). Byte-identity
  claims are per-binary; "GCC locally, MSVC in CI" is safe — cross-compiler comparisons are
  tolerance gates by design.
- **CI `native-msvc`** (windows-latest, preinstalled MSVC): build ALL targets including Vulkan
  code (volk = no import lib, no SDK) + `ctest -LE gpu`. Portability gate — GCC 16 accepts
  GCC-isms MSVC rejects.
- **CI `native-gcc`** (windows-latest + pinned w64devkit 2.8.0 downloaded with retry+SHA256,
  cached): exact-local-parity build + `ctest -LE gpu` including golden parity.
- **GPU tests:** ctest label `gpu`; compiled in both CI jobs, executed only locally via
  `scripts/native/run-gpu-gates.ps1` → machine-readable report in `validation/reports/`
  (release-blocking, not merge-blocking). Mandatory committed report for PRs touching
  `native/shaders/**` or `libs/conduction/src/vk/**`.
- FP flags: GCC `-O2 -std=c++20 -ffp-contract=off`; MSVC `/O2 /std:c++20 /fp:precise` +
  `#pragma fp_contract(off)` forced-include + contraction-canary ctest (an expression whose
  contracted and uncontracted results differ in the last ulp, asserted uncontracted).
- CoolProp compile time: `actions/cache` keyed on {submodule SHA, compiler, config}.

## D-N3 — web-classic branch cut (N0.3 runbook)

Preconditions: M10+M11 merged to main; CI green; native work still on side branch (never
merged).
1. `git checkout main && git pull`; record `CUT_SHA`.
2. `git tag web-classic-base <CUT_SHA>`; `git branch web-classic <CUT_SHA>`; push tag+branch.
3. One commit on `web-classic` only: README top-stamp — snapshot provenance (date, CUT_SHA,
   "web-only snapshot seeding the future OSS drop of the 2D surface; contains no native/
   code; do not merge main into this branch — web fixes reach it by explicit cherry-pick;
   license remains proprietary until a separate OSS grant is published").
4. Protect `web-classic` (no force-push, no deletion).
5. `git rebase web-classic-base native/scaffold` → PR → merge to main. First native commit on
   main is provably after the cut.
6. Log both SHAs in PLAN-E1-native.md Amendment 2.

## D-N4 — License gate

`scripts/license-gate.mjs` on the existing ubuntu job (needs node_modules; the native
MANIFEST check is pure file reading and rides along).
- npm: walk package-lock v3 `packages`; read each package.json `license`; SPDX expressions
  (OR-alternative in allowlist ⇒ OK; AND requires all). `dependencies` violations hard-fail;
  `devDependencies` warn-only.
- native: every path under `native/third_party/` must have a MANIFEST entry; `licenseFile`
  exists and non-empty; `spdx` in buckets.
- Buckets: allow MIT, BSD-2/3, Apache-2.0, ISC, 0BSD, CC0-1.0, Zlib, Unlicense, BSL-1.0;
  flag (requires `mplAcknowledged:true` + printed notice) MPL-2.0, CDDL-1.0; deny GPL-*,
  LGPL-*, AGPL-*, SSPL, BUSL, EUPL.

## D-N5 — N1.2 threading determinism model

Reductions are the only order-sensitive PCG ops (`dot(r,z)`, `dot(p,q)`, `dot(r,r)`, `‖b‖`).
Fix the reduction shape as a constant independent of thread count: n cells split into
**K = 256 fixed contiguous blocks**; each block's partial computed sequentially in index
order into `partials[b]`; the 256 partials combined by a fixed binary tree on the calling
thread. Which thread computes which block cannot affect bits. Elementwise ops are
partition-safe. Thread pool: `std::jthread` + latch-based parallel-for — no TBB, no OpenMP.
Thread count from the request spec and **cannot** change results — that is the acceptance test
(byte-identical T[] and residual history at threads 1 vs 8 vs 16).

## D-N6 — N1.3 GPU architecture (probe blueprint transliterated to f64 CG)

Kernels (GLSL, `GL_EXT_shader_explicit_arithmetic_types` f64, workgroup 256, fixed dispatch
shapes, grid-stride, **no atomics**): `cg_stencil` (`q = A \cdot p` via `nbTable i32[6n]`),
`cg_update_xr` (`x += \alpha p, r -= \alpha q`; α from device scalar buffer), `cg_precond_dot1` (z = r/diag
fused with `r \cdot z` and `r \cdot r` partials), `cg_dot1_pq`, `cg_dot2` (1 workgroup tree-reduces the fixed
1024 partials → `scalars[k]` — the probe's exact pattern), `cg_scalar` (1 thread: α or β),
`cg_update_p`, `cg_true_residual`, `cg_init`. α/β never leave the device. One descriptor set
(≈10 storage buffers + push constants {n, phase}), written once per solve; one pipeline per
kernel; command buffer **pre-recorded per chunk shape and resubmitted**. Chunking: K = 50
iterations per submit *(as designed; since R3 2026-08-15 the shipped schedule is TWO-TIER —
K = 10 fine chunks for the first 50 iterations, K = 50 after — see CG_KERNELS.md invariant 3)*;
8-byte `rr` staging readback and convergence test only at chunk boundaries ⇒ iterate sequence
is a pure function of the input. Tolerance 1e-6 to match TS.
Degradation: `makeConductionBackend()` factory — device enumeration requires `shaderFloat64`;
absent/failed ⇒ N1.2 CPU engine + provenance stamp; CPU floor always ships. Perf budget:
~150–200 B/cell/iter at 333 GB/s ⇒ ~0.3–0.5 ms per 500k-cell iteration (4× headroom under the
≤2 ms gate). Keep instance/device creation in ONE swappable module (N3.0 later extends the
device pick with present support — request R4).

## D-N7 — Golden consumption (ctest side)

- Goldens at repo-root `validation/` (plain JSON + tolerance metadata; plain number arrays —
  shortest-round-trip doubles survive V8→strtod bit-exactly; `Infinity` encoded as the string
  `"Infinity"` exactly like serializeDesign).
- CMake cache var `CRYO_VALIDATION_DIR` (default `${CMAKE_SOURCE_DIR}/../validation`),
  exported to tests via environment; baked default as fallback.
- Shared `native/tests/support/golden.{hpp,cpp}`: JSON loading (nlohmann), tolerance
  comparators (`relTol`/`absTol`/`ulps` from the golden's metadata), f64 array decoding,
  warning comparator.
- **Order-normalized warning sets = sorted multiset of (code, severity) pairs; exact multiset
  equality.** Message strings excluded from the gate (JS vs C++ number formatting); non-gating
  text diff printed in the ctest log. Generator margin rule: every fixture sits ≥1% away from
  every warning threshold it does/doesn't trip.
- Parity comparator ignores `provenance.backend`/`engineVersion` (TS `'e1-0.1.0'`, native
  `'native-0.1.0'`).

## native/ layout

```
native/
  CMakeLists.txt                 # options, third_party, libs, apps, tests
  CMakePresets.json              # dev-w64devkit{,-debug}, ci-msvc, ci-gcc
  README.md                      # build instructions for this exact box + CI notes
  cmake/
    toolchain-w64devkit.cmake    # compilers from $env{CRYO_TOOLCHAIN_ROOT}
                                 # (default C:/Users/Administrator/tools/native-toolchain)
    Warnings.cmake               # -Wall -Wextra -Werror ours; -w for third_party
    CompileShaders.cmake         # glslang custom command; falls back to committed .spv
    CoolProp.cmake               # submodule wiring, static lib, EIGEN_MPL2_ONLY, cacheable
  third_party/                   # per D-N1 + MANIFEST.json
  shaders/                       # cg_*.comp + compiled/cg_*.spv (pinned glslang 16.3.0,
                                 # --target-env vulkan1.2)
  libs/
    core/        # types.hpp contract mirror, design_json, warnings registry, result serializer
    props/       # PropsAPI mirror on CoolProp, propsCache port, sat_table, fluid_tables
    cycle/       # N2.2 transliteration, file-per-module 1:1 with src/engine/cycle
    conduction/  # assembly + cg_cpu (N1.2) + vk/ (N1.3) behind IConductionBackend
  apps/
    smoke/       # N0.2 headless smoke: links GLFW/ImGui/volk, VK instance probe, exits 0
    cryoparity/  # CLI: run all goldens, emit ledger JSON
  tests/
    support/golden.{hpp,cpp}
    *_test.cpp   # one executable per suite; ctest labels: cpu | gpu | golden
```

Repo root adds: `.gitmodules`, `.gitattributes` (`*.spv binary`, `native/** text eol=lf`),
ci.yml jobs, `scripts/license-gate.mjs`, `scripts/native/{fetch-ci-toolchain.ps1,
run-gpu-gates.ps1}`.

## Milestones (tier, effort, acceptance)

| Item | Tier | Acceptance |
|---|---|---|
| N0.2 vendor drop + MANIFEST (2.5 d total) | [S] | tree ≤ 20 MB; every dep LICENSE+UPSTREAM; MANIFEST validates |
| N0.2 CoolProp submodule + CoolProp.cmake ⚠ | [O] | static lib builds under GCC 16 AND MSVC; `third_party/patches/` escape hatch |
| N0.2 CMake skeleton + presets + toolchain file | [S, F reviews layout] | `cmake --preset dev-w64devkit && ninja` green on the box; smoke app creates VK instance via volk, prints deviceName, exits 0 |
| N0.2 shader pipeline | [S] | with glslang: rebuild byte-compares vs committed .spv (`spirv_current`); without: consume committed, test SKIPPED |
| N0.2 CI jobs + fetch script + license gate | [S, F reviews allowlist] | both jobs green; CoolProp cached; fake GPL dep fails; Eigen prints MPL notice; devDep violation warns only |
| N0.3 branch cut (0.25 d) | [S] | runbook D-N3 |
| N1.1 `cryo/types.hpp` contract mirror (2.5 d total) | **[F]** | field-for-field incl. `ChannelFlowSpec.inletQuality` + resolution rule, `initialT` warm start, SolveAudit 5-level enum, `ResultProvenance.engineVersion`, `SUCTION_P1_FLOOR = 0.6` |
| N1.1 design JSON v4 parse/serialize/sanitize | [O] | round-trips `validation/designs/*`; `"Infinity"` revival; unknown-kind rejects; byte-stable re-serialization (ordered_json, %.17g); accepts versions 1–4 |
| N1.1 warnings registry + result serializer | [S] | code/severity tables byte-match TS |
| N1.1 golden/test support lib | [F spec, O impl] | comparator unit tests incl. warning-multiset semantics; env-var golden discovery |
| N1.2 assembly port (3 d total) | [O] | 1D-column and slab anchors exact to 1e-3 K; exclusion semantics match fdm.ts (excludedPower bookkeeping) |
| N1.2 PCG + fixed-block reductions + pool | [O, F reviews reduction shape] | **byte-identical T[] and residual history at threads 1/8/16 and across reruns**; iteration counts within ±10% of TS |
| N1.3 GLSL kernels + committed SPIR-V ⚠ (5 d total) | **[F]** (small, determinism-critical) | reduction shape identical to probe (fixed 1024×256 tree, no atomics) |
| N1.3 VK context (volk, device pick, VMA, timestamps) | [O] | picks discrete GPU; clean feature-absent fallback |
| N1.3 GPU CG engine ⚠ | [O, F review] | byte-identical rerun in-process ×2 AND cross-process (bit compare); GPU vs CPU-f64 within NATIVE_GATES; **≤2 ms/iter @500k** (timestamps, warm-up excluded) |
| N1.3 local gate runner | [S] | emits `validation/reports/gpu-<sha>.json` |
| N2.1 PropsAPI mirror + propsCache port (2.5 d total) | [O; F owns props.hpp] | PropsSI spot checks vs TS-recorded goldens ≤1e-9 rel (same CoolProp version) |
| N2.1 SatTable port + FluidTables | [O, F reviews interpolation] | columns <0.1% off-knot; inletQuality→enthalpy parity <0.1%; SatTable parameterized n, default 128 knot-for-knot with TS |
| N2.2 cycle port ⚠ (5.5 d) | see order below | Gate C1 cycle tolerances |
| C1 hardening (1.5 d) | [O] | cryoparity ledger CLI; 3 consecutive green matrix runs; retro note |

**N2.2 port order** (one PR per row, tests included): 1. constants + solverUtils
[O transliteration, **F review** — the damped-Newton/coordinate-bisection engine everything
sits on]; 2. lineLoss ∥ compressor ∥ hx ∥ captube [O] (hand anchors ported verbatim from
lineLoss.test.ts; **lineLoss.hpp exports singlePhaseDP/twoPhaseDP/ziviMeanDensity for the E1
march — request R3**); 3. loopModel (evalCycleCore v1 fast path + v2 two-pass,
capTubeConditions, pressureBounds, buildStatePoints) [O, **F review**] — carries
SUCTION_P1_FLOOR, `P_1 = \max(P_e - \Delta P_{suc} - evapDP, 0.6 \cdot P_e)`, viscosity fallbacks, SAT_EPS_K
branch structure verbatim; 4. charge + report + warnings + env [O]; 5. singleStage + cascade +
solveSystem [O, **F design + port review**].

**Transliteration conventions (binding):** file-per-module 1:1, identical camelCase names
(`lineLoss.cpp` ↔ `lineLoss.ts`), identical constants and arithmetic association (no
re-bracketing, no cleanup), `double` everywhere, section-anchor comments preserved
("Pass 1:", "State 3 —") so side-by-side review is line-locked. Native provenance stamps
`engineVersion: "native-0.1.0"`.

**Gate C1 cycle tolerances:** every fixture in `validation/golden/cases/cycle-*` —
mdot/Qevap/Qcond/Wcomp/COP/Pe/Pc/P1/P2 ±0.05%, state-point T ±0.02 K, h/s/rho ±0.05%,
x(state 4) ±0.001, charge ±0.05%, lineDrops ±0.1%, warning multiset identical, iterations
±15% report-only; byte-identical rerun of the native result JSON.

## CMake presets

- `dev-w64devkit`: Ninja, toolchain file, `-O2 -ffp-contract=off`, `CRYO_BUILD_GPU=ON`.
- `ci-msvc`: `/fp:precise /W4`, GPU code compiled, `CRYO_GLSLANG=OFF` (committed .spv).
- `ci-gcc`: toolchain file with `CRYO_TOOLCHAIN_ROOT` at the CI-fetched w64devkit.
- Common: `CRYO_VALIDATION_DIR`; third_party warnings off; our libs `-Werror`.

## Gate C1 checklist

- [ ] Three presets build; `ctest -LE gpu` green on all; 3 consecutive green CI runs.
- [ ] Conduction goldens (sample plate 1 mm & 0.5 mm, asymmetric 3-source, ambient on/off):
      CPU-f64 AND GPU-f64 pass |ΔT|∞ ≤ 1e-3 K, Rjc ±0.05% vs WASM goldens.
- [ ] Byte-identity: CPU threads 1/8/16 + rerun; GPU rerun in-process and cross-process.
- [ ] GPU perf ≤2 ms/iter @500k, committed report.
- [ ] Cycle goldens within tolerances incl. identical warning multisets.
- [ ] Props parity <0.1%; PropsSI spot ≤1e-9 rel.
- [ ] License gate green (Eigen MPL flagged+acknowledged); MANIFEST complete; vendor tree
      ≤ 20 MB.
- [ ] web-classic exists per runbook; first native commit on main postdates web-classic-base.

## Effort & risks

~20 agent-days (17–24). Parallelism: N1.2∥N1.3 after N1.1; N2.1∥N1.x; N2.2 starts once
solverUtils lands. Mentor priority: N1.3 > N2.2(loopModel/singleStage) > CoolProp-under-GCC16.

| Risk | L×I | Mitigation |
|---|---|---|
| CoolProp 6.6.0 unclean under GCC 16.1 / MSVC 2022 | M×H | warnings off; per-target std override; `third_party/patches/`; worst case trimmed vendor drop |
| GPU sync bug looks nondeterministic | M×H | probe's proven submit/fence pattern; pre-recorded command buffers; bit-compare rerun test day one; SDK validation layers only if a bug bites (LunarG host unreliable — GitHub mirror) |
| Warning-set gate flaps | M×M | generator margin rule; (code,severity) multiset only |
| SAT_EPS_K branch flip between backends | L×M | branches key on inputs, not computed values; verified in comparator review |
| GCC16-isms rejected by MSVC late | M×M | MSVC CI from N0.2 day one |
| Branch cut waits on M10/M11 | M×L | native proceeds on side branch; only the merge ceremony waits |
| Repo bloat / flaky-network clones | L×M | ≤20 MB vendor tree; single submodule on GitHub |
| No GPU in CI | M×M | compile-only + mandatory local gate report for shader/vk PRs |
