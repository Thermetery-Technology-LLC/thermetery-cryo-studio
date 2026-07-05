# Cryo Studio — native (Track C)

The native truth backend + (later) ImGui workshop. This is the N0.2 scaffold: vendored
third-party tree, CMake skeleton, the headless smoke app, the shader pipeline, and the
determinism ctests. Compute core, cycle port, and the app land in N1–N4.

Everything here is offline after clone **except CoolProp** (one git submodule; see below).

## Layout

```
native/
  CMakeLists.txt        options, third_party, shaders, apps, tests
  CMakePresets.json     dev-w64devkit{,-debug}, ci-msvc, ci-gcc
  cmake/
    toolchain-w64devkit.cmake   GCC + Ninja from $CRYO_TOOLCHAIN_ROOT
    Warnings.cmake              -Wall -Wextra -Werror (ours), -w (third_party), fp-strict
    fp_contract_off.h           MSVC forced-include: #pragma fp_contract(off)
    CompileShaders.cmake        glslang recompile + spirv_current byte-compare (skips w/o glslang)
    CoolProp.cmake              submodule static lib (EIGEN_MPL2_ONLY, third_party warnings off)
  third_party/          vendored deps + MANIFEST.json (CoolProp is a submodule)
  shaders/              *.comp + compiled/*.comp.spv (glslang 16.3.0, --target-env vulkan1.2)
  libs/                 core / props / cycle / conduction   (populated N1+)
  apps/
    smoke/              N0.2 headless: volk init, VK instance, device + shaderFloat64 print
    cryoparity/         golden ledger CLI (N-later)
  tests/                determinism ctests (fp-contraction canary); golden support (N1+)
```

## Build on this box (the only compiler here is w64devkit GCC 16.1.0)

Toolchain lives at `C:\Users\Administrator\tools\native-toolchain`:
w64devkit 2.8.0 (GCC 16.1.0, CMake 4.3.2, Ninja 1.13.2), glslang 16.3.0,
Vulkan-Headers 1.4.356. There is **no MSVC and no Vulkan SDK** locally.

> **PATH matters.** GCC spawns `as`/`ld`/`cc1plus` by PATH lookup. Put the w64devkit `bin`
> directory on PATH *in a shell whose child processes inherit it* (PowerShell works; a plain
> MSYS `export PATH` in some terminals does not propagate to the grandchild `as`). If configure
> fails with `cannot execute 'as'`, that is the cause.

PowerShell:

```powershell
$env:PATH = "C:\Users\Administrator\tools\native-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "C:\Users\Administrator\tools\native-toolchain"
cd native
cmake --preset dev-w64devkit
ninja -C build\dev-w64devkit
ctest --test-dir build\dev-w64devkit --output-on-failure
```

Expected: build green; `apps\smoke\cryo_smoke.exe` prints each device + `shaderFloat64` and
exits 0; ctest runs `spirv_current::smoke.comp` (byte-compare vs committed .spv),
`canary::fp_contract`, and `smoke::run`, all green.

`CRYO_TOOLCHAIN_ROOT` (env) overrides the toolchain root; it defaults to the box path above.
Presets: `dev-w64devkit` (Release), `dev-w64devkit-debug` (Debug).

## Release parity check (`cryoparity`)

`apps/cryoparity` is the parity-ledger CLI a release manager runs before tagging: it executes
the **entire** native-vs-golden parity battery in one invocation and emits a deterministic,
machine-readable ledger. It is the native analogue of the web validation story.

It iterates every system golden under `validation/golden/cases/`:

- `cycle-*`  → `solveSystem` + `makeCoolPropBackend`, gated to the Gate C1 tolerances (same as
  the `cycle::cycle_golden_test` ctest);
- `plate-e0-*` → the conduction backend (CPU by default; `--backend gpu` uses
  `makeConductionBackend(Gpu)`, which degrades to CPU with a recorded reason when no
  shaderFloat64 device is present), gated `|ΔT|∞ ≤ 1e-3 K` + `Rjc ±0.05%` (same as
  `cpu::conduction_golden`);
- `plate-e1-*` → **skipped** with reason "E1 coupled port lands in N4" (listed in the ledger,
  never silently absent).

The target is only built when `CRYO_BUILD_COOLPROP=ON` **and** `CRYO_BUILD_TESTS=ON` (it reuses
`cryo_test_support` for the golden loaders/comparators and the cycle/props libs for the solve).

```powershell
# from a configured build tree (add -DCRYO_BUILD_COOLPROP=ON at configure time)
$env:CRYO_VALIDATION_DIR = "$PWD\..\validation"   # or rely on the baked default
.\build\dev-w64devkit\apps\cryoparity\cryoparity.exe --backend cpu --check-determinism
.\build\dev-w64devkit\apps\cryoparity\cryoparity.exe --backend gpu --check-determinism
```

Options: `--backend cpu|gpu` (default `cpu`), `--out <path>` (default
`validation/reports/parity-<git-sha>.json`), `--check-determinism` (runs the whole battery twice
and asserts the two serialized ledgers are byte-identical), `--help`.

The ledger body carries **no wall-clock timestamps** — it is keyed by the git sha (injected at
configure time as `-DCRYO_GIT_SHA`, with a runtime `../.git` read and an `"unknown"` fallback),
so byte-identical reruns for the same sha+backend hold.

**Exit codes:** `0` = all non-skip cases pass (skips allowed); `1` = at least one case failed
(or a `--check-determinism` mismatch); `2` = usage or environment error (e.g. no `validation/`).

The `cryoparity::smoke` ctest (labels `cpu;coolprop;golden`) runs the CLI on the CPU backend and
asserts exit 0 plus a ledger with ≥5 non-skip cases, all `pass`. Committed reference ledgers for
both backends live at `validation/reports/parity-<sha>-{cpu,gpu}.json`.

## CoolProp submodule

CoolProp is the one submodule (pinned to the tag matching `coolprop-wasm ^6.6.0`). A fresh
clone must init it recursively (fmtlib, msgpack-c, Eigen come with it):

```powershell
git submodule update --init --recursive native/third_party/CoolProp
```

`cmake/CoolProp.cmake` builds it as a static lib with third-party warnings off,
`EIGEN_MPL2_ONLY` defined (Eigen is MPL-2.0, "flag" bucket — acknowledged in MANIFEST.json).
See `cmake/CoolProp.cmake` and, if present, `third_party/patches/APPLY.md` for any patches
applied to build it under GCC 16.

## Shaders

`shaders/*.comp` are the GLSL sources; `shaders/compiled/*.comp.spv` are the committed
SPIR-V bytes (the exact bytes validated on the 6800M). Apps load the **committed** `.spv`.
When glslang is present the build recompiles and the `spirv_current` ctest byte-compares the
fresh output against the committed file (drift guard); when glslang is absent (e.g. MSVC CI),
the committed `.spv` is used and `spirv_current` is SKIPPED.

Recompile manually:

```powershell
& "$env:CRYO_TOOLCHAIN_ROOT\glslang\bin\glslang.exe" -V --target-env vulkan1.2 -S comp `
  shaders\smoke.comp -o shaders\compiled\smoke.comp.spv
```

## Floating-point / determinism policy (D-N2)

- GCC: `-O2 -std=c++20 -ffp-contract=off`
- MSVC: `/O2 /std:c++20 /fp:precise` + `cmake/fp_contract_off.h` forced-included
  (`#pragma fp_contract(off)` in every TU)
- The `canary::fp_contract` ctest asserts `a*b+c` is *not* fused into an FMA — if a build
  turns contraction back on, it fails, catching the cross-compiler divergence early.

## CI (see `.github/workflows/ci.yml`)

Two Windows jobs, both compile all targets (volk needs no Vulkan SDK / import lib) and run
`ctest -LE gpu` (GPU-labeled tests are compiled but executed only locally):

- **native-msvc** (`ci-msvc` preset): windows-latest preinstalled MSVC — the portability gate
  (catches GCC-16-isms MSVC rejects). `CRYO_GLSLANG=OFF` (committed .spv).
- **native-gcc** (`ci-gcc` preset): windows-latest + w64devkit 2.8.0 fetched with retry+SHA256
  by `scripts/native/fetch-ci-toolchain.ps1` (cached) — exact-local parity. `CRYO_GLSLANG=OFF`.

Both presets set `CRYO_GLSLANG=OFF`, so **CI needs no glslang** — the build/ctest is green from
the committed `.spv` and `spirv_current` is SKIPPED. (glslang publishes prebuilt Windows
binaries only on its rolling `main-tot` release, which cannot be SHA-pinned; the fetch script
can optionally pull it to enable the drift check, but it is never build- or merge-blocking.)

GPU gates run locally via `scripts/native/run-gpu-gates.ps1` → `validation/reports/gpu-<sha>.json`.

> **CI jobs are untested-in-CI as of N0.2** — they cannot be validated on this box (no MSVC, no
> Actions runner). They are wired per D-N2 and expected to need a first-run iteration.
