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

Uses the vendored toolchain at `D:\cryo-toolchain` (w64devkit GCC + CMake + Ninja); MSVC is
not required locally. From `native/`:

```powershell
$bin = "D:\cryo-toolchain\w64devkit\bin"; $env:Path = "$bin;$env:Path"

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
.\build\dev-w64devkit\apps\cryostudio\cryostudio.exe                         # empty Builder document
.\build\dev-w64devkit\apps\cryostudio\cryostudio.exe --open my.design.json   # load a design
.\build\dev-w64devkit\apps\cryostudio\cryostudio.exe --open my.design.json --mesh part.stl  # load + import STL
```

The four top-level views mirror the web app: **Builder**, **Workshop**, **Plate Lab**, and
**Results**. The window layout persists to `%APPDATA%\CryoStudio\imgui.ini`. File ▸ Open / Save
uses native Win32 dialogs; saving preserves document sections that the app does not model.

Window startup accepts at most one source: `--open <design.json>`, `--load-demo <id>`,
`--demo-run <id>`, or `--plate-demo <design.json>`. `--demo-run` and `--plate-demo` also submit
the corresponding solve after engine boot. `--mesh` is the transform-aware STL import modifier
for `--open`; `--import-stl` is the equivalent modifier for `--plate-demo`. `--ws-demo` may be
added to land on Workshop after staging.

The Plate Lab's **CPU solver threads** setting applies to the next solve for the current
session, including CPU fallback from the GPU engine. `0` selects automatic sizing; a positive
value requests that many CPU solver threads. Start the app with `--cpu-threads 8` to seed this
setting, or use the same option with headless plate, loop, and transient commands. Accepted values
are integers from `0` to `256`; malformed or missing values exit with status `2`. This execution
setting is not saved into design files.

Without an explicit width, automatic sizing keeps grids below 16,384 active cells serial,
then admits a pool of up to four workers. It also uses a coarser one-worker-per-32,768-cell
budget for wider pools, taking the larger width. The wider budget rounds down to powers of two
to balance fixed reduction blocks, capped at 32 or the available logical processors, whichever
is smaller. The full hardware cap is retained when reached. On a 64-thread host this selects
four workers at 32k active cells, 16 at 500k,
and 32 at 4M. The `CRYO_SOLVER_THREADS` environment variable can supply a process default
(`0` for automatic, `1`–`256` for an explicit width); a positive session/CLI setting takes
precedence. The environment setting is latched on first use in the process. The engine disclosure
reports the CPU width used.
The transient command retains its single-thread reference march and its default four-thread
validation replay; a positive `--cpu-threads` replaces the replay width.

### Code ownership

`main.cpp` is intentionally only the process router: parse options, run one selected headless
command, or transfer ownership to `runWindowedApp`. Headless precedence and execution live in
`headless_dispatch` and `headless_runner`; GLFW/Vulkan/ImGui lifetime stays in `window_app`.
Window-side worker transitions are isolated in `window_async_controller`, startup source policy in
`window_staging`, and component enter/exit policy in `window_view_transition`. The mirrored
`ui/view_registry` / web `viewRegistry.ts` pair owns stable view keys, labels, and dock titles.

## Run — scripting and verification

Most command modes exit without opening a window. `--frames` is the exception: it opens the real
Vulkan/ImGui window, renders the requested number of frames, and then exits cleanly.

| Flag | Effect |
|---|---|
| `--frames N` | Open the window, render N frames, then exit 0 (render-loop smoke test). |
| `--dump-field <out.bmp>` | Solve, write the colorized 2D mid-z slice as a BMP. |
| `--dump-3d <out.bmp>` | Solve, write the 3D surface-voxel render as a BMP. |
| `--cam <az> <el>` | Camera azimuth/elevation (deg) for `--dump-3d` + the interactive default. |
| `--open <design.json>` | Use this design as the source for a compatible command or window startup. |
| `--mesh <file.stl>` | Supply legacy solve geometry, or import the STL into a windowed `--open`. |
| `--solve-async` | Self-test: run the solve on the solver thread; assert it matches the sync solve. |
| `--save-roundtrip <in> <out>` | Self-test: open, save (doc-preserving + fresh), re-open, compare. |
| `--credits` | Print the embedded third-party manifest. |
| `--cpu-threads N` | CPU solver threads for this session/command; `0` = auto, range `0`–`256`. |

Example — render the R134a E1 design (needs a `CRYO_BUILD_COOLPROP=ON` build):

```powershell
.\cryostudio.exe --open ..\..\..\..\validation\designs\plate-e1-sample-r134a.design.json --dump-3d e1.bmp
```

## Status

See [`docs/design/e2-native-app-status.md`](../../../docs/design/e2-native-app-status.md) for the
DONE / deferred breakdown (the E2E gate, E1 support, viz, and the remaining GPU-render / GPU-solve
performance refinements).
