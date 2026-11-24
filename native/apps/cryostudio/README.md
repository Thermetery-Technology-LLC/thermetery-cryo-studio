# Cryo Studio (native app)

The native Cryo Studio desktop application — a GLFW + Vulkan + Dear ImGui (docking) window that
builds refrigeration systems, runs cycle and cold-plate simulations, and renders plate results.
It reads web-authored v5 designs and preserves document sections it does not model. The native
product has its own physics and feature roadmap.

## Where the executable is

The full app-dev build produces this executable (the `build/` tree is git-ignored):

```
native/build/dev-w64devkit-full/apps/cryostudio/cryostudio.exe
```

The Windows executable needs no MinGW runtime DLLs or PATH setup. Vulkan is loaded from the
driver at runtime. For a portable package, keep `shaders/compiled` beside the executable for GPU
conduction; the build-tree executable can use its configured source-tree shader path. The local
release script packages the executable and shaders together; see [the native build guide](../../README.md).

## Build

Uses the vendored toolchain at `D:\cryo-toolchain` (w64devkit GCC + CMake + Ninja); MSVC is
not required locally. From `native/`:

```powershell
$env:PATH = "D:\cryo-toolchain\w64devkit\bin;" + $env:PATH
$env:CRYO_TOOLCHAIN_ROOT = "D:\cryo-toolchain"
cmake --preset dev-w64devkit-full
cmake --build build/dev-w64devkit-full --target cryostudio
```

The full preset enables CoolProp, needed for cycle and fluid-property-dependent plate solves.
Initialize its submodule recursively on a fresh clone as described in the native build guide.
The lighter `dev-w64devkit` preset omits CoolProp for narrower library work.

## Run — interactive window

Double-click the exe, or:

```powershell
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe                         # empty Builder document
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open my.design.json   # load a design
.\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open my.design.json --mesh part.stl  # load + import STL
```

The four top-level views are: **Builder**, **Workshop**, **Plate Lab**, and
**Results**. The window layout persists to `%APPDATA%\CryoStudio\imgui.ini`. File ▸ Open / Save
uses native Win32 dialogs; saving preserves document sections that the app does not model.

**File ▸ Open Recent** lists the ten most recently opened or saved design files, newest first.
Selecting one uses the same unsaved-changes prompt as **Open**. Cryo Studio stores the list in
`recent.json` under `%APPDATA%\CryoStudio` on Windows, or `$XDG_STATE_HOME/CryoStudio` on Linux
with `$HOME/.local/state/CryoStudio` as the fallback (a relative `XDG_STATE_HOME` or `HOME` is
ignored). A selected entry whose file is gone is reported and dropped without the prompt. Pass
`--state-dir <dir>` to use a different folder. Window smoke tests using `--frames` access the list
only when given `--state-dir`.

**File ▸ Export** writes a result to a file, after Save As. Its items are *Cycle state points (CSV)*,
*Cycle summary (CSV)*, *Plate summary (CSV)*, *Coolant channel march (CSV)*, *Per-source results
(CSV)*, *Temperature field for ParaView (VTK)* and *Transient march (CSV)*. An item is enabled only
when the result it exports exists and is ok; a greyed-out item shows its reason when hovered, and
no item re-solves. A save dialog opens with a default name (the table name with dashes and the local
date, for example `plate-summary-2026-11-24.csv`, `temperature-field-2026-11-24.vtk`); Cancel
writes nothing. Every CSV file starts with the stamp block (app version, commit, engine version,
`input_hash`, mesh, `exported_utc`) and says `inputs_current: false` when the inputs were edited
after the run; such a result is still exported, never refused. The VTK file carries no stamp block:
its title holds the release line, the `input_hash` and `units=m,C`, plus `inputs_current=false`
for a result whose inputs changed. The files come from the same builders and writer as
`--export-dir`, so a file exported from the menu equals the one the command line writes for the
same result, apart from `exported_utc`.

The last two items, *Window image (PNG)* and *Plate viewport image (PNG)*, save what the screen
shows as an 8-bit RGB PNG: the window below the main menu bar, or the Plate Lab viewport (field,
legend and controls). After the click the menu closes for one frame, then the next frame is copied
out of the swapchain once and a one-line footer is drawn over the bottom of the captured area for
that frame only: `<release line> | result: <cycle|plate|none> | <input_hash> | <mesh> |
<exported_utc>`, plus `| inputs_current: false` for a stale result (it wraps at its separators in a
narrow viewport). The window image stamps the cycle result in Builder and Results, the viewport's
result in Plate Lab and `result: none` elsewhere; the viewport image needs an ok result in the
viewport (a retained earlier result counts, stamped not current). Default names are
`window-image-<date>.png` and `plate-viewport-image-<date>.png`. The items are disabled with the
reason when the display driver cannot copy the swapchain (no `TRANSFER_SRC`), its pixel format is
not one of the eight 8-bit RGB orders the crop reads, or the window is minimized.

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
`window_staging`, and component enter/exit policy in `window_view_transition`. The native
`ui/view_registry` owns stable view keys, labels, and dock titles.

## Run — scripting and verification

Most command modes exit without opening a window. `--frames` is the exception: it opens the real
Vulkan/ImGui window, renders the requested number of frames, and then exits cleanly.

| Flag | Effect |
|---|---|
| `--frames N` | Open the window, render N frames, then exit 0 (render-loop smoke test). |
| `--state-dir <dir>` | Override the window session's state directory for Open Recent. |
| `--dump-field <out.bmp>` | Solve, write the colorized 2D mid-z slice as a BMP. |
| `--dump-3d <out.bmp>` | Solve, write the 3D surface-voxel render as a BMP. |
| `--cam <az> <el>` | Camera azimuth/elevation (deg) for `--dump-3d` + the interactive default. |
| `--open <design.json>` | Use this design as the source for a compatible command or window startup. |
| `--mesh <file.stl>` | Supply legacy solve geometry, or import the STL into a windowed `--open`. |
| `--solve-async` | Self-test: run the solve on the solver thread; assert it matches the sync solve. |
| `--save-roundtrip <in> <out>` | Self-test: open, save (doc-preserving + fresh), re-open, compare. |
| `--credits` | Print the embedded third-party manifest. |
| `--cpu-threads N` | CPU solver threads for this session/command; `0` = auto, range `0`–`256`. |
| `--run-cycle` | Solve a cycle from `--open` or `--load-demo`; `--dump-results-json <path>` writes results. |
| `--run-plate` | Solve the plate in an `--open` design; `--dump-plate-json <path>` writes results. |
| `--run-plate-loop` | Solve the plate loop in an `--open` design; `--dump-plate-loop-json <path>` writes results. |
| `--export-dir <dir>` | With `--run-cycle`, `--run-plate` or `--run-plate-loop`: after an ok run, write the result tables as stamped CSV files (`cycle_state_points.csv` and `cycle_summary.csv`, or `plate_summary.csv`, `plate_channel_march.csv` and `plate_sources.csv`) into the existing directory `<dir>`, replacing files of the same name. A plate or loop run also writes `temperature_field.vtk`, the 3-D temperature field as legacy binary VTK for ParaView, in metres and degrees C (its title ends with the run's `input_hash` and `units=m,C`). A loop run writes the plate tables and field of its hottest station. The CSV files use the same builders and screen units as the window's export. |
| `--export-time <YYYY-MM-DDTHH:MM:SSZ>` | With `--export-dir`: the UTC time written as `exported_utc`, so two runs give identical files. Exactly this 20-character form; without it the wall clock is used. |
| `--run-transient` | Run the transient in an `--open` design; `--dump-transient-json <path>` writes results. |
| `--plate-backend cpu\|gpu` | Request a GPU backend for supported headless plate commands; unavailable GPU returns 125 (skip). |

Example — render the R134a E1 design from the repository root (requires the full build):

```powershell
.\native\build\dev-w64devkit-full\apps\cryostudio\cryostudio.exe --open .\validation\designs\plate-e1-sample-r134a.design.json --dump-3d e1.bmp
```

## Status

The [E2 status record](../../../docs/design/e2-native-app-status.md) documents that milestone,
not the full current product. See the [project ledger](../../../docs/PLAN-v2.md) for later work
and decisions.
