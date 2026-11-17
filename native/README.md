# Cryo Studio — native (Track C)

The native implementation is the open-source C++20/Vulkan/Dear ImGui desktop app together with its
thermodynamic, cycle, CHT, and validation libraries. It reads web-authored v5 design files,
preserves unmodelled document keys, and owns its physics, performance work, and feature roadmap
independently from the web app.
As of Cryo Studio 0.8.0 (`fbbb33f`), the native app, cycle, plate, and E10 SLHX components are
shipped.

Everything here is offline after clone **except CoolProp** (one git submodule; see below).

## Layout

```
native/
  CMakeLists.txt        options, third_party, shaders, apps, tests
  CMakePresets.json     local Windows and Linux presets, ci-msvc, ci-gcc
  cmake/
    toolchain-w64devkit.cmake   GCC + Ninja from $CRYO_TOOLCHAIN_ROOT
    toolchain-mingw-cross.cmake Linux->Windows compile-only check (Ubuntu mingw-w64 GCC 13)
    Warnings.cmake              -Wall -Wextra -Werror (ours), -w (third_party), fp-strict
    fp_contract_off.h           MSVC forced-include: #pragma fp_contract(off)
    CompileShaders.cmake        glslang recompile + spirv_current byte-compare (skips w/o glslang)
    CoolProp.cmake              submodule static lib (EIGEN_MPL2_ONLY, third_party warnings off)
  third_party/          vendored deps + MANIFEST.json (CoolProp is a submodule)
  shaders/              *.comp + compiled/*.comp.spv (glslang 16.3.0, --target-env vulkan1.2)
  libs/                 core / props / cycle / conduction / plate / coupled / app
  apps/
    smoke/              headless Vulkan and shader smoke checks
    cryostudio/         native desktop application
    cryoparity/         fail-closed native-vs-golden parity ledger
  tests/                determinism, solver, component, and golden-parity ctests
```

## Build on this box (the only compiler here is w64devkit GCC 16.1.0)

Toolchain lives at `D:\cryo-toolchain`:
w64devkit 2.8.0 (GCC 16.1.0, CMake 4.3.2, Ninja 1.13.2), glslang 16.3.0,
Vulkan-Headers 1.4.356. There is **no MSVC and no Vulkan SDK** locally.

> **PATH matters.** GCC spawns `as`/`ld`/`cc1plus` by PATH lookup. Put the w64devkit `bin`
> directory on PATH *in a shell whose child processes inherit it* (PowerShell works; a plain
> MSYS `export PATH` in some terminals does not propagate to the grandchild `as`). If configure
> fails with `cannot execute 'as'`, that is the cause.

PowerShell:

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cd native
cmake --preset dev-w64devkit-full
ninja -C build\dev-w64devkit-full
ctest --test-dir build\dev-w64devkit-full --output-on-failure
```

Expected: the configured targets build and `ctest` runs the full registered suite. The smoke
binary reports the available Vulkan device capabilities; the native app and parity checks are
built when their configured dependencies are enabled.

`CRYO_TOOLCHAIN_ROOT` is authoritative; scripts and presets derive tool paths from it.
`dev-w64devkit-full` is the CoolProp-enabled app preset. The lighter
`dev-w64devkit` and debug variants remain useful for narrower library work.

## Checking the Windows build from Linux (mingw-w64 cross check)

The real Windows toolchain is w64devkit, which runs only on Windows. Any Linux machine with
Ubuntu's mingw-w64 can still compile and link the whole tree for Windows, so the `#ifdef _WIN32`
branches do not go unbuilt until someone reaches a Windows box. The packages are
`g++-mingw-w64-x86-64-posix` (the posix-thread variant) and `cmake`, `ninja-build`. From `native/`:

```bash
cmake --preset check-mingw-cross
cmake --build --preset check-mingw-cross -j 8
```

The build directory is `build/check-mingw-cross`. The preset uses `cmake/toolchain-mingw-cross.cmake`,
whose header comment explains its three allowances (forwarding headers for mixed-case Windows
includes, one `-Wno-error=stringop-overflow` for a GCC 13 libstdc++ false positive, and a static
runtime link). Add `-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache` to the
configure command to cache objects.

What it proves: every target, test included, compiles and links for x86-64 Windows with the
project's `-Wall -Wextra -Werror` flags, with the `_WIN32` branches selected.

What it does not prove:

- **Nothing is executed.** The `.exe` files cannot run on the build host, so there is no test
  preset. Windows behaviour is still checked only by running the battery on Windows.
- **It is GCC 13, not the w64devkit GCC 16.1** that the shipped build uses, so a diagnostic or
  language-conformance difference between the two can still show up only on Windows.
- **It is not MSVC.** The `native-msvc` check is the only second-compiler gate.

## Transitional parity tooling (`cryoparity`)

`apps/cryoparity` is the legacy parity-ledger CLI. The current local release script still executes
the **entire** native-vs-golden parity battery in one invocation and emits a deterministic,
machine-readable ledger, so keep it green until the dismantlement epic removes or repurposes it.
It is no longer a permanent cross-engine product promise: native determinism and native ctests are
the durable gates, while web goldens gate the web engine.

It iterates every ownership entry for the system goldens under `validation/golden/cases/`.
Aggregate cycle and E0 cases run directly; specialized component, plate, and transient cases are
delegated to their named native ctest owners. The ownership manifest is fail-closed: a missing,
extra, malformed, or unimplemented owner is a parity failure, never a skip.

The target is only built when `CRYO_BUILD_COOLPROP=ON` **and** `CRYO_BUILD_TESTS=ON` (it reuses
`cryo_test_support` for the golden loaders/comparators and the cycle/props libs for the solve).

```powershell
# from native/ after configuring and building dev-w64devkit-full
$env:CRYO_VALIDATION_DIR = "$PWD\..\validation"   # or rely on the baked default
.\build\dev-w64devkit-full\apps\cryoparity\cryoparity.exe --backend cpu --check-determinism
.\build\dev-w64devkit-full\apps\cryoparity\cryoparity.exe --backend gpu --check-determinism
```

Options: `--backend cpu|gpu` (default `cpu`), `--out <path>` (default
`validation/reports/parity-<git-sha>.json`), `--check-determinism` (runs the whole battery twice
and asserts the two serialized ledgers are byte-identical), `--help`.

The ledger body carries **no wall-clock timestamps** — it is keyed by the git sha (injected at
configure time as `-DCRYO_GIT_SHA`, with a runtime `../.git` read and an `"unknown"` fallback),
so byte-identical reruns for the same sha+backend hold.

**Exit codes:** `0` = every direct case and delegated ownership check passes; `1` = at least
one case or ownership check failed (or a `--check-determinism` mismatch); `2` = usage or
environment error (e.g. no `validation/`).

The `cryoparity::smoke` ctest (labels `cpu;coolprop;golden`) runs the CLI on the CPU backend and
asserts a successful, fully owned ledger. Committed reference ledgers for both backends live at
`validation/reports/parity-<sha>-{cpu,gpu}.json`.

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

The workflow is `workflow_dispatch` only. It includes web checks and one non-blocking Windows portability job:

- **native-msvc** (`ci-msvc` preset): `windows-latest` with preinstalled MSVC. It compiles the
  native targets and runs `ctest -LE gpu`, catching MSVC portability failures that the local
  w64devkit GCC release lane cannot.

The CI preset uses committed SPIR-V with `CRYO_GLSLANG=OFF`; shader drift and GPU execution stay
in the local release lane.

GPU gates run locally via `scripts/native/run-gpu-gates.ps1` → `validation/reports/gpu-<sha>.json`.

> GitHub Actions is a non-blocking portability canary. The release gate is run locally with
> `scripts/native/release.ps1`: a clean-clone build, the full `ctest` suite (including GPU
> coverage where available), GPU gates, and the currently transitional CPU/GPU `cryoparity`
> checks.
