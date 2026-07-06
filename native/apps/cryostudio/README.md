# Cryo Studio (native app)

The native Cryo Studio desktop application — a GLFW + Vulkan + Dear ImGui (docking) window that
opens a cold-plate design, runs the conjugate-heat-transfer (CHT) solve, and renders the
temperature field in 2D and 3D. It is the front end to the native CHT lab (`libs/plate`, N4) and
shares the design-file format with the web builder.

## Where the executable is

There is **no installer** — it's a from-source build artifact (the `build/` tree is git-ignored):

```
native/build/dev-w64devkit/apps/cryostudio/cryostudio.exe
```

It is **self-contained**: it imports only standard Windows system DLLs (`kernel32`, `user32`,
`gdi32`, `shell32`, `ole32`, `msvcrt`) and loads `vulkan-1.dll` from the GPU driver at runtime. No
mingw runtime DLLs, no PATH setup — you can double-click it or run it from any shell/any folder.

## Build

Uses the vendored toolchain at `~/tools/native-toolchain` (w64devkit GCC + CMake + Ninja); MSVC is
not required locally. From `native/`:

```powershell
$bin = "C:\Users\Administrator\tools\native-toolchain\w64devkit\bin"; $env:Path = "$bin;$env:Path"

# Configure once (E0 build — no CoolProp; channels-off designs only):
cmake --preset dev-w64devkit
# …or enable the E1 coupled solve (channels → CoolProp saturation table):
cmake -S . -B build/dev-w64devkit -DCRYO_BUILD_COOLPROP=ON

# Build just the app:
cmake --build build/dev-w64devkit --target cryostudio
```

`CRYO_BUILD_COOLPROP=ON` links the props lane so a channels-enabled (E1) design can build its
saturation table and run the coupled solve; without it the app still opens E1 designs but rejects
the solve with a clear message (E0 designs always work).

## Run — interactive window

Double-click the exe, or:

```powershell
.\build\dev-w64devkit\apps\cryostudio\cryostudio.exe            # sample plate
.\build\dev-w64devkit\apps\cryostudio\cryostudio.exe --open my.design.json          # a design
.\build\dev-w64devkit\apps\cryostudio\cryostudio.exe --open my.design.json --mesh part.stl  # + STL geometry
```

The window opens with a dockspace and panels (layout persists to
`%APPDATA%\CryoStudio\imgui.ini`):

- **Plate & Channels** — edit `k`, `hCoolant`, `Tcoolant`, `load power`; **Run CHT solve** (runs
  off the UI thread, non-blocking); the **3D surface view** toggle; the **z slice** slider (2D).
- **Viewport** — the temperature field. Default is the **2D z-slice** (hover to probe a voxel's
  temperature); tick **3D surface view** for the shaded 3D plate (**left-drag to orbit** the
  camera).
- **Results** — Tmax, TbaseAvg, Rjc, total power, wetted area, energy balance, CG iterations.
- **Warnings** — every solver warning by severity; a red "solve degraded" banner appears in
  Results on a critical warning.
- **File ▸ Open / Save** — native Win32 dialogs. Save is document-preserving: sections the app
  doesn't model (channels/ambient/workshop) round-trip losslessly.
- **Help ▸ About / Credits** — the bundled third-party components + licenses.

## Run — headless (CI / scripting / verification)

All of these exit without opening a window:

| Flag | Effect |
|---|---|
| `--frames N` | Render N frames then exit 0 (render-loop smoke test). |
| `--dump-field <out.bmp>` | Solve, write the colorized 2D mid-z slice as a BMP. |
| `--dump-3d <out.bmp>` | Solve, write the 3D surface-voxel render as a BMP. |
| `--cam <az> <el>` | Camera azimuth/elevation (deg) for `--dump-3d` + the interactive default. |
| `--open <design.json>` | Solve this design instead of the built-in sample (with any of the above). |
| `--mesh <file.stl>` | Supply the geometry for a design that names an imported (non-sample) mesh. |
| `--solve-async` | Self-test: run the solve on the solver thread; assert it matches the sync solve. |
| `--save-roundtrip <in> <out>` | Self-test: open, save (doc-preserving + fresh), re-open, compare. |
| `--credits` | Print the embedded third-party manifest. |

Example — render the R134a E1 design (needs a `CRYO_BUILD_COOLPROP=ON` build):

```powershell
.\cryostudio.exe --open ..\..\..\..\validation\designs\plate-e1-sample-r134a.design.json --dump-3d e1.bmp
```

## Status

See [`docs/design/e2-native-app-status.md`](../../../docs/design/e2-native-app-status.md) for the
DONE / deferred breakdown (the E2E gate, E1 support, viz, and the remaining GPU-render / GPU-solve
performance refinements).
